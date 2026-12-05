#include "solar/game/pathfinding/PathExecutor.h"

#include "solar/core/ChatStyle.h"
#include "solar/game/pathfinding/CoarseRoute.h"
#include "solar/game/pathfinding/MotionMath.h"
#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/pathfinding/Pathfinder.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/CorrectPlayerMovePredictionPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <limits>
#include <optional>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMaximumReplans = 64;
constexpr size_t kHistoryLength = 32;
constexpr std::chrono::seconds kSearchTimeout{30};
constexpr std::chrono::milliseconds kPartialDelay{12};
constexpr std::chrono::milliseconds kShortPartialDelay{40};
constexpr std::chrono::milliseconds kSearchInterval{10};
constexpr std::chrono::seconds kEmptySearchTimeout{3};
constexpr std::chrono::milliseconds kContinuationWait{400};
constexpr std::chrono::milliseconds kSurfaceProbeTimeout{250};
constexpr float kSurfaceSegmentLength = 8.0f;
constexpr float kSegmentCornerCosine = 0.87f;
constexpr float kActionSpeed = 0.1f;

Vector3f vector(const MotionVector &value) {
    return {value.x, value.y, value.z};
}

MotionVector motionVector(const Vector3f &value) {
    return {value.x, value.y, value.z};
}

bool finite(const MotionVector &value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

float horizontalDistance(const MotionVector &left, const MotionVector &right) {
    return std::sqrt((left - right).horizontalLengthSquared());
}

void lookAt(MotionInput &input, const MotionVector &feet, const MotionVector &point, float limit) {
    const MotionVector delta = point - MotionVector{feet.x, feet.y + kPlayerEyeHeight, feet.z};
    const float yaw = std::atan2(-delta.x, delta.z) * 180.0f / motion::Pi;
    const float pitch = -std::atan2(delta.y, std::sqrt(delta.horizontalLengthSquared())) * 180.0f / motion::Pi;
    input.yaw = std::remainder(input.yaw + std::clamp(std::remainder(yaw - input.yaw, 360.0f), -limit, limit), 360.0f);
    input.pitch += std::clamp(pitch - input.pitch, -limit, limit);
}

bool lookingAt(const MotionInput &input, const MotionVector &feet, const MotionVector &point) {
    const auto delta = point - MotionVector{feet.x, feet.y + kPlayerEyeHeight, feet.z};
    const float yaw = std::atan2(-delta.x, delta.z) * 180.0f / motion::Pi;
    const float pitch = -std::atan2(delta.y, std::sqrt(delta.horizontalLengthSquared())) * 180.0f / motion::Pi;
    return std::abs(std::remainder(yaw - input.yaw, 360.0f)) < 0.1f && std::abs(pitch - input.pitch) < 0.1f;
}

}

struct PathExecutor::State {
    struct History {
        int64_t tick;
        MovementSimulator after;
        MotionInput input;
    };

    ModuleContext &context;
    World &world;
    const BlockWorld &blocks;
    int64_t &wireTick;
    int64_t &clientTick;
    NavigationWorld terrain;
    NavigationWorld routeTerrain;
    NavigationWorld continuationTerrain;
    CoarseRoute surfaceFinder;
    Pathfinder finder;
    MovementSimulator motion;
    PathOptions options;
    MotionVector destination;
    MotionVector goal;
    std::vector<MotionVector> surfaceRoute;
    size_t surfaceCursor = 0;
    size_t pathSurfaceCursor = 0;
    size_t pendingSurfaceCursor = 0;
    size_t querySurfaceCursor = 0;
    size_t querySurfaceBase = 0;
    bool probingSurface = false;
    bool surfaceAvailable = false;
    bool surfaceRejected = false;
    bool queryGuided = false;
    MovementSimulator queryStart;
    float queryYaw = 0.0f;
    std::vector<PathStep> path;
    std::vector<PathStep> pendingPath;
    std::optional<MovementSimulator> pathEnd;
    std::optional<MovementSimulator> pendingEnd;
    float pathEndYaw = 0.0f;
    float pendingEndYaw = 0.0f;
    bool planningAhead = false;
    bool lookaheadAttempted = false;
    size_t index = 0;
    size_t actionIndex = 0;
    int edgeTicks = 0;
    int actionTicks = 0;
    int waitTicks = 0;
    int cooldown = 0;
    int replans = 0;
    int originalSlot = -1;
    int selectedToolSlot = -1;
    int selectedToolNetId = 0;
    int selectedToolEfficiency = 0;
    std::string selectedToolName;
    MotionInput previous;
    BreakProgress mining;
    uint32_t actionNetworkId = 0;
    bool waiting = false;
    bool selecting = false;
    bool running = false;
    bool needPlan = false;
    bool teleportAck = false;
    PathExecutionStatus status = PathExecutionStatus::Idle;
    std::string detail;
    Clock::time_point searchStarted;
    Clock::time_point lastSearchSlice;
    std::deque<History> history;
    std::optional<ItemStackRequest> clientRequest;
    std::optional<ItemUseTransaction> clientUse;

    State(ModuleContext &sessionContext, World &sessionWorld, const BlockWorld &sessionBlocks, int64_t &sentTick,
          int64_t &receivedTick)
        : context(sessionContext), world(sessionWorld), blocks(sessionBlocks), wireTick(sentTick),
          clientTick(receivedTick), terrain(sessionBlocks), routeTerrain(sessionBlocks), continuationTerrain(sessionBlocks), surfaceFinder(terrain),
          finder(terrain, [this](const BlockPos &block, const MotionVector &feet, bool grounded) {
              const auto value = blocks.blockAt(block.x, block.y, block.z);
              if (!value.found() || !options.allowBreaking ||
                  std::find(options.reservedBlocks.begin(), options.reservedBlocks.end(), block) !=
                      options.reservedBlocks.end() ||
                  std::find(options.protectedBlocks.begin(), options.protectedBlocks.end(), value.state->name) !=
                      options.protectedBlocks.end()) {
                  return std::optional<PathAction>{};
              }
              return costs().breaking(block, feet, grounded, options.toolPolicy);
          }) {
    }

    PathCost costs() const {
        return PathCost(blocks, terrain, context.inventory(), world.player());
    }

    void watch() {
        routeTerrain.watchRoute(motion.position(), path, index);
    }

    void abortMining() {
        if (waiting) {
            mining.reset();
        } else {
            mining.abort(context, world.player().runtimeId);
        }
        waiting = false;
        selecting = false;
        actionTicks = 0;
        waitTicks = 0;
        selectedToolSlot = -1;
    }

    void stop(const std::string &reason = {}, PathExecutionStatus result = PathExecutionStatus::Cancelled) {
        abortMining();
        finder.cancel();
        surfaceFinder.cancel();
        surfaceRoute.clear();
        probingSurface = false;
        surfaceAvailable = false;
        surfaceRejected = false;
        path.clear();
        pendingPath.clear();
        pathEnd.reset();
        pendingEnd.reset();
        continuationTerrain.endWatch();
        planningAhead = false;
        lookaheadAttempted = false;
        history.clear();
        clientRequest.reset();
        clientUse.reset();
        running = false;
        needPlan = false;
        status = reason.empty() ? result : PathExecutionStatus::Failed;
        detail = reason.empty() ? (result == PathExecutionStatus::Arrived ? "Destination reached." : "Navigation cancelled.")
                               : reason;
        if (originalSlot >= 0) {
            context.inventory().select(originalSlot);
        }
        originalSlot = -1;
        if (!reason.empty() && !options.quietFailures) {
            context.message(chat::failure(reason));
        }
    }

    void invalidateSurface() {
        surfaceFinder.cancel();
        probingSurface = false;
        surfaceRoute.clear();
        surfaceCursor = pathSurfaceCursor = pendingSurfaceCursor = 0;
        surfaceAvailable = false;
        surfaceRejected = false;
    }

    void replan(const std::string &reason = "Route changed; searching again.", bool preserveSurface = false) {
        abortMining();
        finder.cancel();
        surfaceFinder.cancel();
        probingSurface = false;
        if (!preserveSurface) {
            invalidateSurface();
        }
        path.clear();
        pendingPath.clear();
        pathEnd.reset();
        pendingEnd.reset();
        continuationTerrain.endWatch();
        planningAhead = false;
        lookaheadAttempted = false;
        index = 0;
        actionIndex = 0;
        edgeTicks = 0;
        needPlan = true;
        status = PathExecutionStatus::Searching;
        detail = reason;
        searchStarted = Clock::now();
        lastSearchSlice = {};
        if (++replans > kMaximumReplans) {
            stop("Navigation stopped after repeated route changes.");
        }
    }

    void settings() {
        const auto &player = world.player();
        motion.setEffects(effectLevel(player, 8), effectLevel(player, 24), effectLevel(player, 27) > 0,
                          effectLevel(player, 33) > 0);
        motion.setHunger(player.hunger);
    }

    bool atDestination() const {
        const auto position = motion.position();
        const auto delta = position - destination;
        const bool settled = (motion.grounded() || terrain.water(position) || terrain.climbable(position)) &&
                             motion.currentVelocity().horizontalLengthSquared() <= options.stopSpeed * options.stopSpeed;
        if (!settled) return false;
        if (delta.horizontalLengthSquared() + delta.y * delta.y <=
            options.arrivalTolerance * options.arrivalTolerance * 2.0f) {
            return true;
        }
        return motion.grounded() &&
               delta.horizontalLengthSquared() <= options.passTolerance * options.passTolerance &&
               delta.y <= 0.0f && delta.y > -1.0f;
    }

    void beginPhysicsSearch() {
        if (!planningAhead) {
            queryStart = motion;
            queryYaw = previous.yaw;
        }
        goal = destination;
        querySurfaceBase = planningAhead ? pathSurfaceCursor : surfaceCursor;
        querySurfaceCursor = querySurfaceBase;
        queryGuided = surfaceAvailable;
        if (queryGuided) {
            size_t first = querySurfaceBase;
            while (first < surfaceRoute.size() &&
                   (surfaceRoute[first] - queryStart.position()).lengthSquared() < 0.4f * 0.4f) ++first;
            querySurfaceBase = first;
            querySurfaceCursor = first;
            if (first < surfaceRoute.size()) {
                size_t chosen = first;
                float length = (surfaceRoute[first] - queryStart.position()).lengthSquared();
                length = std::sqrt(length);
                MotionVector direction = surfaceRoute[first] - queryStart.position();
                for (size_t i = first + 1; i < surfaceRoute.size(); ++i) {
                    const auto edge = surfaceRoute[i] - surfaceRoute[i - 1];
                    const float distance = std::sqrt(edge.lengthSquared());
                    const float directionLength = std::sqrt(direction.horizontalLengthSquared());
                    const float edgeLength = std::sqrt(edge.horizontalLengthSquared());
                    if (directionLength > 0.01f && edgeLength > 0.01f &&
                        (direction.x * edge.x + direction.z * edge.z) / (directionLength * edgeLength) < kSegmentCornerCosine)
                        break;
                    if (length + distance > kSurfaceSegmentLength) break;
                    chosen = i;
                    length += distance;
                    direction = edge;
                }
                goal = surfaceRoute[chosen];
                querySurfaceCursor = chosen + 1;
            }
        }
        PathQuery query;
        query.start = queryStart;
        query.destination = goal;
        query.yaw = queryYaw;
        query.options = options;
        if (queryGuided) {
            query.options.allowBreaking = false;
            query.options.allowPlacement = false;
        }
        query.material = costs().material(options.placementBlocks);
        query.equipment = costs().equipment();
        query.stopAtDestination = (goal - destination).lengthSquared() < 0.01f;
        finder.begin(query);
    }

    void beginSearch(bool ahead = false) {
        planningAhead = ahead;
        if (ahead) lookaheadAttempted = true;
        queryStart = ahead && pathEnd ? *pathEnd : motion;
        queryYaw = ahead ? pathEndYaw : previous.yaw;
        searchStarted = Clock::now();
        lastSearchSlice = {};
        if (!ahead) status = PathExecutionStatus::Searching;
        if (detail.empty()) {
            detail = "Searching for the destination.";
        }
        needPlan = false;
        if (!surfaceAvailable && !surfaceRejected && !atDestination() && terrain.clear(destination, false)) {
            auto surfaceOptions = options;
            surfaceOptions.allowBreaking = false;
            surfaceOptions.allowPlacement = false;
            surfaceFinder.begin(queryStart.position(), destination, surfaceOptions, true);
            probingSurface = true;
        } else {
            probingSurface = false;
            beginPhysicsSearch();
        }
    }

    bool canPlanAhead() const {
        if (!pathEnd || path.empty() ||
            (pathEnd->position() - destination).lengthSquared() <=
                options.arrivalTolerance * options.arrivalTolerance * 2.0f) {
            return false;
        }
        for (size_t step = index; step < path.size(); ++step) {
            const size_t first = step == index ? actionIndex : 0;
            if (first < path[step].actions.size()) return false;
        }
        return true;
    }

    void follow(std::vector<PathStep> route, std::optional<MovementSimulator> end, float yaw,
                size_t endpointCursor = 0) {
        path = std::move(route);
        pathEnd = std::move(end);
        pathEndYaw = yaw;
        pathSurfaceCursor = endpointCursor;
        index = 0;
        actionIndex = 0;
        edgeTicks = 0;
        planningAhead = false;
        lookaheadAttempted = false;
        status = PathExecutionStatus::Moving;
        detail = queryGuided
                     ? "Following a walkable route via " + std::to_string(goal.x) + ", " +
                           std::to_string(goal.y) + ", " + std::to_string(goal.z) + "."
                     : "Following the route; planning the next segment while moving.";
        watch();
        if (canPlanAhead()) beginSearch(true);
    }

    void acceptSearch(bool partial, const std::vector<PathStep> *published = nullptr) {
        if (!planningAhead && (motion.position() - queryStart.position()).lengthSquared() > 0.5f * 0.5f) {
            finder.cancel();
            beginPhysicsSearch();
            return;
        }
        std::vector<PathStep> route = published ? *published : finder.path();
        auto end = partial ? finder.partialMotion() : finder.terminalMotion();
        const float yaw = partial ? finder.partialYaw() : finder.terminalYaw();
        const size_t nextCursor = queryGuided && end &&
            (end->position() - goal).lengthSquared() < 0.4f * 0.4f ? querySurfaceCursor : querySurfaceBase;
        finder.cancel();
        if (planningAhead) {
            pendingPath = std::move(route);
            pendingEnd = std::move(end);
            pendingEndYaw = yaw;
            pendingSurfaceCursor = nextCursor;
            if (pathEnd) continuationTerrain.watchRoute(pathEnd->position(), pendingPath, 0);
            planningAhead = false;
        } else {
            if (route.empty()) {
                if (atDestination()) stop({}, PathExecutionStatus::Arrived);
                else stop("Navigation could not get any closer to the destination.");
                return;
            }
            follow(std::move(route), std::move(end), yaw, nextCursor);
        }
    }

    void changedSearch() {
        if (planningAhead && !routeTerrain.changed()) {
            finder.cancel();
            invalidateSurface();
            planningAhead = false;
            if (canPlanAhead()) beginSearch(true);
        } else {
            replan("Route changed; searching again.");
        }
    }

    void advanceSearch() {
        if (!planningAhead && path.empty() && atDestination()) {
            stop({}, PathExecutionStatus::Arrived);
            return;
        }
        if (needPlan) beginSearch();
        if (probingSurface) {
            const auto now = Clock::now();
            if (lastSearchSlice != Clock::time_point{} && now - lastSearchSlice < kSearchInterval) return;
            lastSearchSlice = now;
            const auto surfaceStatus = surfaceFinder.advance();
            if (surfaceStatus == PathStatus::Changed) {
                surfaceFinder.cancel();
                probingSurface = false;
                changedSearch();
                return;
            }
            if (surfaceStatus == PathStatus::Searching && now - searchStarted < kSurfaceProbeTimeout) return;
            if (surfaceStatus == PathStatus::Found) {
                surfaceRoute = surfaceFinder.result().waypoints;
                surfaceCursor = 0;
                pathSurfaceCursor = 0;
                surfaceAvailable = true;
            } else {
                surfaceRejected = true;
            }
            surfaceFinder.cancel();
            probingSurface = false;
            beginPhysicsSearch();
            return;
        }
        auto state = finder.status();
        if (state == PathStatus::Changed) {
            changedSearch();
            return;
        }
        if (state == PathStatus::Searching) {
            const auto now = Clock::now();
            if (lastSearchSlice != Clock::time_point{} && now - lastSearchSlice < kSearchInterval) return;
            lastSearchSlice = now;
            state = finder.advance();
        } else if (state != PathStatus::Unreachable && state != PathStatus::Exhausted) {
            return;
        } else {
            const auto now = Clock::now();
            if (lastSearchSlice != Clock::time_point{} && now - lastSearchSlice < kSearchInterval) return;
            lastSearchSlice = now;
        }
        if (state == PathStatus::Found) {
            acceptSearch(false);
        } else if (state == PathStatus::Searching) {
            const auto elapsed = Clock::now() - searchStarted;
            if (elapsed >= kPartialDelay) {
                const auto &candidate = finder.partialPath();
                if (finder.status() == PathStatus::Changed) {
                    changedSearch();
                    return;
                }
                if (candidate.empty()) {
                    if (!planningAhead && elapsed >= kEmptySearchTimeout) {
                        stop("Navigation could not get any closer to the destination.");
                    }
                    return;
                }
                const auto end = finder.partialMotion();
                const bool interaction = std::any_of(candidate.begin(), candidate.end(),
                    [](const PathStep &step) { return !step.actions.empty(); });
                const MotionVector start = planningAhead && pathEnd ? pathEnd->position() : motion.position();
                if (end && (interaction || (end->position() - start).lengthSquared() >= 9.0f ||
                            elapsed >= kShortPartialDelay)) {
                    acceptSearch(true, &candidate);
                }
            }
        } else if (state == PathStatus::Changed) {
            changedSearch();
        } else if (state == PathStatus::Unreachable || state == PathStatus::Exhausted) {
            const auto &candidate = finder.partialPath();
            if (finder.status() == PathStatus::Changed) {
                changedSearch();
            } else if (!candidate.empty() && finder.partialMotion()) {
                acceptSearch(true, &candidate);
            } else if (finder.partialPending()) {
                return;
            } else if (planningAhead) {
                finder.cancel();
                planningAhead = false;
            } else {
                stop("Navigation could not find a route within its search limits.");
            }
        }
    }

    void sync(const PlayerAuthInputPacket &input, const MotionTick &tick) {
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(world.player().runtimeId);
        move.mPosition = input.mPosition;
        move.mRotation = input.mRotation;
        move.mOnGround = tick.onGround;
        move.mMode = MovePlayerMode::Normal;
        move.mTick = clientTick;
        context.sendToPlayer(move);
    }

    PlayerAuthInputPacket encode(const MotionInput &input, const MotionTick &tick, const PlayerAuthInputPacket &client) {
        PlayerAuthInputPacket packet = client;
        packet.mInputData.clear();
        packet.mPlayerActions.clear();
        packet.mHasItemUseTransaction = false;
        packet.mHasItemStackRequest = false;
        packet.mTick = ++wireTick;
        packet.mPosition = {tick.position.x, tick.position.y + kPlayerEyeHeight, tick.position.z};
        packet.mDelta = vector(tick.velocity);
        packet.mRotation = {input.pitch, input.yaw, input.yaw};
        packet.mMotionX = tick.moveSideways;
        packet.mMotionY = tick.moveForward;
        const float length = std::sqrt(input.sideways * input.sideways + input.forward * input.forward);
        const float scale = length > 1.0f ? 1.0f / length : 1.0f;
        packet.mRawMoveVectorX = input.sideways * scale;
        packet.mRawMoveVectorY = input.forward * scale;
        packet.mInteractRotationX = input.pitch;
        packet.mInteractRotationY = input.yaw;
        const float yaw = input.yaw * motion::Pi / 180.0f;
        const float pitch = input.pitch * motion::Pi / 180.0f;
        packet.mCameraOrientation = {-std::sin(yaw) * std::cos(pitch), -std::sin(pitch),
                                     std::cos(yaw) * std::cos(pitch)};
        const auto flag = [&packet](bool set, PlayerAuthInputData value) {
            if (set) {
                packet.mInputData.push_back(static_cast<int32_t>(value));
            }
        };
        flag(input.forward > 0, PlayerAuthInputData::Up);
        flag(input.forward < 0, PlayerAuthInputData::Down);
        flag(input.sideways > 0, PlayerAuthInputData::Left);
        flag(input.sideways < 0, PlayerAuthInputData::Right);
        flag(input.forward > 0 && input.sideways > 0, PlayerAuthInputData::UpLeft);
        flag(input.forward > 0 && input.sideways < 0, PlayerAuthInputData::UpRight);
        flag(input.forward < 0 && input.sideways > 0, PlayerAuthInputData::DownLeft);
        flag(input.forward < 0 && input.sideways < 0, PlayerAuthInputData::DownRight);
        flag(input.jump, PlayerAuthInputData::JumpDown);
        flag(input.jump, PlayerAuthInputData::JumpCurrentRaw);
        flag(input.jump, PlayerAuthInputData::Jumping);
        flag(input.jump && !previous.jump, PlayerAuthInputData::JumpPressedRaw);
        flag(!input.jump && previous.jump, PlayerAuthInputData::JumpReleasedRaw);
        flag(tick.startedJump, PlayerAuthInputData::StartJumping);
        flag(input.sneak, PlayerAuthInputData::SneakCurrentRaw);
        flag(input.sneak && !previous.sneak, PlayerAuthInputData::SneakPressedRaw);
        flag(!input.sneak && previous.sneak, PlayerAuthInputData::SneakReleasedRaw);
        flag(tick.sneaking, PlayerAuthInputData::Sneaking);
        flag(tick.sneaking, PlayerAuthInputData::SneakDown);
        flag(tick.startSneaking, PlayerAuthInputData::StartSneaking);
        flag(tick.stopSneaking, PlayerAuthInputData::StopSneaking);
        flag(tick.forcedSneak, PlayerAuthInputData::PersistSneak);
        flag(tick.sprinting, PlayerAuthInputData::SprintDown);
        flag(tick.sprinting, PlayerAuthInputData::Sprinting);
        flag(tick.startSprinting, PlayerAuthInputData::StartSprinting);
        flag(tick.stopSprinting, PlayerAuthInputData::StopSprinting);
        flag(tick.startSwimming, PlayerAuthInputData::StartSwimming);
        flag(tick.stopSwimming, PlayerAuthInputData::StopSwimming);
        flag(tick.startCrawling, PlayerAuthInputData::StartCrawling);
        flag(tick.stopCrawling, PlayerAuthInputData::StopCrawling);
        flag(tick.horizontalCollision, PlayerAuthInputData::HorizontalCollision);
        flag(tick.verticalCollision, PlayerAuthInputData::VerticalCollision);
        flag(teleportAck, PlayerAuthInputData::HandleTeleport);
        teleportAck = false;
        return packet;
    }

    void attachClientActions(PlayerAuthInputPacket &packet) {
        if (clientUse && !packet.mHasItemUseTransaction) {
            packet.mItemUseTransaction = *clientUse;
            packet.mItemUseTransaction.mPlayerPosition = packet.mPosition;
            packet.mHasItemUseTransaction = true;
            addInputFlag(packet, PlayerAuthInputData::PerformItemInteraction);
        }
        if (clientRequest) {
            packet.mItemStackRequest = *clientRequest;
            packet.mHasItemStackRequest = true;
            addInputFlag(packet, PlayerAuthInputData::PerformItemStackRequest);
        }
        clientUse.reset();
        clientRequest.reset();
    }

    bool selectTool(const PathAction &task) {
        auto &inventory = context.inventory();
        if (inventory.pending()) {
            if (++waitTicks > options.acknowledgementTicks) {
                stop("Navigation inventory confirmation timed out.");
            }
            return false;
        }
        if (selecting) {
            selecting = false;
            if (selectedToolSlot < 0 || inventory.selectedSlot() != selectedToolSlot ||
                itemIdentifier(inventory.heldItem()) != selectedToolName ||
                enchantmentLevel(inventory.heldItem(), 15) != selectedToolEfficiency) {
                stop("Navigation tool selection was rejected.");
                return false;
            }
            inventory.select(selectedToolSlot);
            selectedToolNetId = inventory.heldItem().mNetId;
            waitTicks = 0;
            return false;
        }
        if (selectedToolSlot >= 0) {
            if (inventory.selectedSlot() != selectedToolSlot || inventory.heldItem().mNetId != selectedToolNetId ||
                itemIdentifier(inventory.heldItem()) != selectedToolName) {
                replan("Route changed; searching again.");
                return false;
            }
            return true;
        }
        int slot = task.slot;
        if (task.kind == PathActionKind::Break) {
            const auto best = costs().breaking(task.block, motion.position(), motion.grounded(), options.toolPolicy);
            if (!best) {
                stop("Navigation cannot break this block.");
                return false;
            }
            slot = best->slot;
        } else {
            const auto found = inventory.find(task.item);
            if (!found) {
                stop("Navigation ran out of building blocks.");
                return false;
            }
            slot = found->slot;
        }
        const auto chosen = inventory.item({ContainerKind::Inventory, slot});
        selectedToolName = itemIdentifier(chosen);
        selectedToolEfficiency = enchantmentLevel(chosen, 15);
        selectedToolSlot = slot < Inventory::kHotbarSize ? slot : inventory.selectedSlot();
        if (slot >= Inventory::kHotbarSize &&
            !inventory.swap({ContainerKind::Inventory, slot}, {ContainerKind::Inventory, selectedToolSlot})) {
            stop("Navigation could not move the selected tool.");
            return false;
        }
        if (!inventory.select(selectedToolSlot)) {
            stop("Navigation could not select the tool.");
            return false;
        }
        selecting = true;
        waitTicks = 0;
        return false;
    }

    std::optional<BlockAim> prepareAction(MotionInput &input) {
        if (index >= path.size() || actionIndex >= path[index].actions.size() || cooldown > 0) {
            return std::nullopt;
        }
        const auto task = path[index].actions[actionIndex];
        const auto lookup = blocks.blockAt(task.block.x, task.block.y, task.block.z);
        if (!lookup.found()) {
            replan("Route changed; searching again.");
            return std::nullopt;
        }
        if ((task.kind == PathActionKind::Break &&
             (!options.allowBreaking ||
              std::find(options.reservedBlocks.begin(), options.reservedBlocks.end(), task.block) !=
                  options.reservedBlocks.end() ||
              std::find(options.protectedBlocks.begin(), options.protectedBlocks.end(),
                                                 lookup.state->name) != options.protectedBlocks.end())) ||
            (task.kind == PathActionKind::Place &&
             (!options.allowPlacement ||
              (!options.placementBlocks.empty() &&
               std::find(options.placementBlocks.begin(), options.placementBlocks.end(), task.item) ==
                   options.placementBlocks.end())))) {
            replan("Block restrictions changed; searching for a permitted route.");
            return std::nullopt;
        }
        if (waiting) {
            const bool changed = lookup.networkId != actionNetworkId;
            const bool accepted = task.kind == PathActionKind::Break ? changed && terrain.boxes(task.block).empty()
                                                                     : changed && lookup.state->name == task.item &&
                                                                           !terrain.boxes(task.block).empty();
            if (accepted) {
                abortMining();
                ++actionIndex;
                cooldown = task.kind == PathActionKind::Break ? kDestroyDelayTicks : options.placementTicks;
                watch();
                return std::nullopt;
            }
            if (++waitTicks > options.acknowledgementTicks) {
                stop("Navigation block action was not confirmed by the server.");
            }
            return std::nullopt;
        }
        if (task.kind == PathActionKind::Break && terrain.air(task.block)) {
            ++actionIndex;
            return std::nullopt;
        }
        if (!mining.target() && std::sqrt(motion.currentVelocity().horizontalLengthSquared()) > kActionSpeed) {
            return std::nullopt;
        }
        if (!selectTool(task) || !running) {
            return std::nullopt;
        }
        const auto feet = motion.position();
        const MotionVector eye{feet.x, feet.y + kPlayerEyeHeight, feet.z};
        const auto hit =
            task.kind == PathActionKind::Break ? terrain.aim(eye, task.block) : terrain.placement(eye, task.block);
        if (!hit) {
            replan("Route changed; searching again.");
            return std::nullopt;
        }
        lookAt(input, feet, hit->lookPoint, options.turnDegreesPerTick);
        if (!lookingAt(input, feet, hit->lookPoint)) {
            return std::nullopt;
        }
        if (task.kind == PathActionKind::Place) {
            input.sneak = true;
            const CollisionBox placed{float(task.block.x), float(task.block.y), float(task.block.z),
                                      task.block.x + 1.0f, task.block.y + 1.0f, task.block.z + 1.0f};
            const CollisionBox ownBody{
                feet.x - 0.3f, feet.y, feet.z - 0.3f, feet.x + 0.3f, feet.y + motion::StandingHeight, feet.z + 0.3f};
            if (ownBody.intersects(placed)) {
                input = Pathfinder::steer(motion, path[index], previous.yaw, edgeTicks++, options, costs().equipment());
                if (task.block.x == int(std::floor(feet.x)) && task.block.z == int(std::floor(feet.z))) {
                    input.jump = true;
                }
                return std::nullopt;
            }
            for (const auto &[id, entity] : world.entities()) {
                if (id == world.player().runtimeId) {
                    continue;
                }
                const auto position = entity.feetPosition();
                const CollisionBox body{position.x - 0.3f, position.y,        position.z - 0.3f,
                                        position.x + 0.3f, position.y + 1.8f, position.z + 0.3f};
                if (body.intersects(placed)) {
                    stop("Navigation placement is occupied by an entity.");
                    return std::nullopt;
                }
            }
        }
        return hit;
    }

    void interact(PlayerAuthInputPacket &packet, const MotionTick &tick, const BlockAim &aim) {
        if (index >= path.size() || actionIndex >= path[index].actions.size()) {
            return;
        }
        const auto task = path[index].actions[actionIndex];
        const auto value = blocks.blockAt(aim.block.x, aim.block.y, aim.block.z);
        if (!value.found()) {
            replan("Route changed; searching again.");
            return;
        }
        if (task.kind == PathActionKind::Break &&
            (!options.allowBreaking ||
             std::find(options.reservedBlocks.begin(), options.reservedBlocks.end(), task.block) !=
                 options.reservedBlocks.end() ||
             std::find(options.protectedBlocks.begin(), options.protectedBlocks.end(),
                                                value.state->name) != options.protectedBlocks.end())) {
            replan("Protected block encountered; searching for another route.");
            return;
        }
        if (task.kind == PathActionKind::Place &&
            (!options.allowPlacement || itemIdentifier(context.inventory().heldItem()) != task.item ||
             (!options.placementBlocks.empty() &&
              std::find(options.placementBlocks.begin(), options.placementBlocks.end(), task.item) ==
                  options.placementBlocks.end()))) {
            replan("Placement material changed; searching for a permitted route.");
            return;
        }
        if (task.kind == PathActionKind::Break) {
            const auto facts = costs().conditions(context.inventory().heldItem(), tick.position, tick.onGround);
            if (options.toolPolicy != MiningToolPolicy::Any &&
                (!canHarvestBlock(value.state->name, facts.heldItem) ||
                 (options.toolPolicy == MiningToolPolicy::HarvestWithoutSilkTouch &&
                  enchantmentLevel(context.inventory().heldItem(), 16) > 0))) {
                replan("Harvesting tool changed; selecting another tool.");
                return;
            }
            const float rate = world.player().gameMode == 1 ? 1.0f : destroyProgressPerTick(value.state->name, facts);
            if (!std::isfinite(rate) || rate <= 0.0f || ++actionTicks > options.maximumBreakTicks) {
                stop("Navigation mining exceeded its time limit.");
                return;
            }
            const auto step = mining.advance(packet, aim, value.networkId, rate, world.player().serverBlockBreaking);
            if (step == BreakStep::Changed) {
                replan("Route changed; searching again.");
                return;
            }
            if (step == BreakStep::Mining) {
                return;
            }
            actionNetworkId = value.networkId;
        }
        const auto &inventory = context.inventory();
        if (task.kind == PathActionKind::Break) {
            if (!world.player().serverBlockBreaking) {
                writeBlockUse(packet, BlockUseKind::Destroy, aim, inventory.selectedSlot(), inventory.heldItem(),
                              value);
            }
        } else {
            context.sendToServer(clickBlockTransaction(aim, inventory.selectedSlot(), inventory.heldItem(),
                                                       packet.mPosition));
        }
        waiting = true;
        waitTicks = 0;
        if (task.kind == PathActionKind::Place) {
            actionNetworkId = blocks.blockAt(task.block.x, task.block.y, task.block.z).networkId;
        }
    }

    bool routeChanged() {
        return !waiting && !mining.target() && !needPlan && !path.empty() && routeTerrain.changed();
    }

    bool tick(PlayerAuthInputPacket &client) {
        if (!world.player().initialized || world.player().health <= 0.0f ||
            wireTick == std::numeric_limits<int64_t>::max()) {
            stop("Navigation stopped because the player or movement tick is unavailable.");
            return false;
        }
        settings();
        if (cooldown > 0) {
            --cooldown;
        }
        MotionInput input = costs().equipment();
        input.yaw = previous.yaw;
        input.pitch = previous.pitch;
        input.sneak = terrain.climbable(motion.position());
        if (routeChanged()) {
            replan("Route changed; searching again.");
        }
        if (!pendingPath.empty() && continuationTerrain.changed()) {
            pendingPath.clear();
            pendingEnd.reset();
            continuationTerrain.endWatch();
            invalidateSurface();
            lookaheadAttempted = false;
        }
        if (!running) {
            return false;
        }
        advanceSearch();
        if (!running) {
            return false;
        }
        if (finder.status() == PathStatus::Searching && Clock::now() - searchStarted > kSearchTimeout) {
            stop("Navigation route search timed out.");
            return false;
        }
        if (!path.empty() && index >= path.size()) {
            if (atDestination()) {
                stop({}, PathExecutionStatus::Arrived);
                return false;
            }
            const bool matchedEndpoint = pathEnd &&
                horizontalDistance(motion.position(), pathEnd->position()) <= options.passTolerance &&
                std::abs(motion.position().y - pathEnd->position().y) <= options.passHeight &&
                motion.grounded() == pathEnd->grounded();
            if (matchedEndpoint) surfaceCursor = pathSurfaceCursor;
            if (!pendingPath.empty() && matchedEndpoint) {
                auto next = std::move(pendingPath);
                auto nextEnd = std::move(pendingEnd);
                pendingPath.clear();
                pendingEnd.reset();
                replans = 0;
                follow(std::move(next), std::move(nextEnd), pendingEndYaw, pendingSurfaceCursor);
            } else if (!matchedEndpoint || !planningAhead) {
                replans = 0;
                replan("Route segment completed; continuing from the current position.", matchedEndpoint);
                advanceSearch();
            } else if (Clock::now() - searchStarted < kContinuationWait) {
                detail = "Waiting for a safe continuation of the route.";
            } else {
                replans = 0;
                replan("Route segment completed; continuing from the current position.", true);
                advanceSearch();
            }
        }
        if (!running) return false;
        if (!lookaheadAttempted && pendingPath.empty() && finder.status() == PathStatus::Idle && canPlanAhead())
            beginSearch(true);
        std::optional<BlockAim> hit;
        if (index < path.size()) {
            if (actionIndex < path[index].actions.size()) {
                hit = prepareAction(input);
            } else if (cooldown == 0) {
                input = Pathfinder::steer(motion, path[index], previous.yaw, edgeTicks++, options, costs().equipment());
            }
        }
        if (!running) {
            return false;
        }
        MotionTick tick;
        if (!terrain.simulate(motion, input, tick)) {
            stop("Navigation stopped at unknown or unsafe terrain.");
            return false;
        }
        auto packet = encode(input, tick, client);
        if (hit && lookingAt(input, tick.position, hit->lookPoint)) {
            interact(packet, tick, *hit);
        }
        attachClientActions(packet);
        sync(packet, tick);
        client = std::move(packet);
        previous = input;
        history.push_back({wireTick, motion, input});
        while (history.size() > kHistoryLength) {
            history.pop_front();
        }
        if (!running) {
            return true;
        }
        if (index < path.size() && actionIndex >= path[index].actions.size()) {
            if (Pathfinder::arrived(motion, path[index], terrain, options)) {
                ++index;
                actionIndex = 0;
                edgeTicks = 0;
                selectedToolSlot = -1;
                watch();
            } else if (edgeTicks > options.maximumEdgeTicks) {
                replan("Route changed; searching again.");
            }
        }
        return true;
    }

    bool replay(std::deque<History>::iterator found, const MotionVector &position, const MotionVector *velocity,
                bool grounded) {
        if (routeTerrain.changed()) {
            return false;
        }
        auto replayed = found->after;
        replayed.correct(position, velocity ? *velocity : found->after.currentVelocity(), grounded);
        for (auto entry = std::next(found); entry != history.end(); ++entry) {
            replayed.takeSettings(entry->after);
            MotionTick result;
            if (!terrain.simulate(replayed, entry->input, result)) {
                return false;
            }
        }
        replayed.takeSettings(motion);
        replayed.keepPendingKnockback(motion);
        motion = std::move(replayed);
        return true;
    }

    void correct(int64_t tick, const MotionVector &position, const MotionVector *velocity, bool grounded, bool hard) {
        if (!finite(position) || (velocity && !finite(*velocity))) {
            stop("Navigation received an invalid movement correction.");
            return;
        }
        const auto found = std::find_if(history.begin(), history.end(), [tick](const History &entry) {
            return entry.tick == tick;
        });
        const bool replayed = !hard && found != history.end() && replay(found, position, velocity, grounded);
        history.clear();
        if (replayed) {
            detail = "Server correction replayed; continuing the route.";
            if (!path.empty()) {
                watch();
            }
            return;
        }
        const auto live = motion;
        motion.reset(position);
        motion.correct(position, velocity ? *velocity : MotionVector{}, grounded);
        if (!hard) {
            motion.keepPendingKnockback(live);
        }
        replan("Server corrected movement; searching from the corrected position.");
    }

    void merge(const PlayerAuthInputPacket &input) {
        if (input.mHasItemStackRequest &&
            input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformItemStackRequest))) {
            clientRequest = input.mItemStackRequest;
        }
        if (!mining.target() && !waiting && input.mHasItemUseTransaction &&
            input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformItemInteraction))) {
            clientUse = input.mItemUseTransaction;
        }
    }
};

PathExecutor::PathExecutor(ModuleContext &context, World &world, const BlockWorld &blocks, int64_t &wireTick,
                           int64_t &clientTick)
    : state_(std::make_unique<State>(context, world, blocks, wireTick, clientTick)) {
}

PathExecutor::~PathExecutor() = default;

bool PathExecutor::active() const {
    return state_->running;
}

PathExecutionStatus PathExecutor::status() const {
    return state_->status;
}

std::string PathExecutor::detail() const {
    return state_->detail;
}

std::vector<Position> PathExecutor::points() const {
    const auto &state = *state_;
    std::vector<Position> result;
    if (!state.running || state.path.empty()) {
        return result;
    }
    const auto current = state.motion.position();
    result.push_back({current.x, current.y, current.z});
    for (size_t i = state.index; i < state.path.size(); ++i) {
        const auto &point = state.path[i].destination;
        result.push_back({point.x, point.y, point.z});
    }
    return result;
}

std::optional<BlockPos> PathExecutor::breakTarget() const {
    const auto &state = *state_;
    if (!state.running || state.needPlan) return std::nullopt;
    for (size_t step = state.index; step < state.path.size(); ++step) {
        const auto &actions = state.path[step].actions;
        for (size_t action = step == state.index ? state.actionIndex : 0; action < actions.size(); ++action) {
            const auto &task = actions[action];
            if (task.kind != PathActionKind::Break) continue;
            const auto block = state.blocks.blockAt(task.block.x, task.block.y, task.block.z);
            if (block.found() && !state.terrain.air(task.block)) return task.block;
        }
    }
    return std::nullopt;
}

bool PathExecutor::breaking() const {
    const auto &state = *state_;
    if (!state.running || state.index >= state.path.size() ||
        state.actionIndex >= state.path[state.index].actions.size()) return false;
    return state.path[state.index].actions[state.actionIndex].kind == PathActionKind::Break &&
           (state.mining.target().has_value() || state.waiting);
}

void PathExecutor::cancel(const std::string &reason) {
    if (state_->running) {
        state_->stop();
        if (!reason.empty()) {
            state_->detail = reason;
        }
    }
}

void PathExecutor::reset() {
    auto &state = *state_;
    const bool interrupted = state.running;
    state.mining.reset();
    state.originalSlot = -1;
    state.stop();
    state.previous = {};
    state.teleportAck = false;
    state.status = interrupted ? PathExecutionStatus::Cancelled : PathExecutionStatus::Idle;
    state.detail = interrupted ? "Navigation cancelled because the world session changed." : "";
}

bool PathExecutor::start(const Position &destination, const PathOptions &options) {
    auto &state = *state_;
    if (state.running) {
        return false;
    }
    if (!state.world.player().initialized || state.world.player().health <= 0.0f ||
        !std::isfinite(destination.x) || !std::isfinite(destination.y) ||
        !std::isfinite(destination.z)) {
        return false;
    }
    state.options = options;
    state.destination = {float(destination.x), float(destination.y) - kPlayerEyeHeight, float(destination.z)};
    const auto &player = state.world.player();
    const auto feet = player.feetPosition();
    state.motion = MovementSimulator{};
    state.motion.correct(motionVector(feet), motionVector(player.velocity), player.onGround);
    const auto speed = player.attributes.find("minecraft:movement");
    if (speed != player.attributes.end()) {
        state.motion.setMovementSpeed(speed->second, 0.1f);
    }
    state.previous = {};
    state.previous.yaw = player.yaw;
    state.previous.pitch = player.pitch;
    state.originalSlot = state.context.inventory().selectedSlot();
    state.running = true;
    state.status = PathExecutionStatus::Searching;
    state.replans = 0;
    state.cooldown = 0;
    state.replan("Searching for a route to the destination.");
    return true;
}

void PathExecutor::update() {
    if (state_->running) {
        state_->advanceSearch();
    }
}

bool PathExecutor::drive(PlayerAuthInputPacket &input) {
    auto &state = *state_;
    if (!state.running) {
        return false;
    }
    state.merge(input);
    return state.tick(input);
}

bool PathExecutor::observes(MinecraftPacketIds id) {
    return id == MinecraftPacketIds::MovePlayer || id == MinecraftPacketIds::CorrectPlayerMovePrediction ||
           id == MinecraftPacketIds::SetActorMotion || id == MinecraftPacketIds::UpdateAttributes ||
           id == MinecraftPacketIds::SetActorData || id == MinecraftPacketIds::MobEffect;
}

void PathExecutor::observe(const Packet &packet) {
    auto &state = *state_;
    if (!state.running) {
        return;
    }
    const auto &player = state.world.player();
    switch (packet.getId()) {
    case MinecraftPacketIds::MovePlayer: {
        const auto &move = static_cast<const MovePlayerPacket &>(packet);
        if (static_cast<uint64_t>(move.mRuntimeActorId) != player.runtimeId ||
            move.mMode == MovePlayerMode::HeadRotation) {
            return;
        }
        const MotionVector feet{move.mPosition.x, move.mPosition.y - kPlayerEyeHeight, move.mPosition.z};
        const bool hard = move.mMode == MovePlayerMode::Teleport || move.mMode == MovePlayerMode::Respawn;
        state.correct(move.mTick, feet, nullptr, move.mOnGround, hard);
        state.teleportAck = move.mMode == MovePlayerMode::Teleport;
        break;
    }
    case MinecraftPacketIds::CorrectPlayerMovePrediction: {
        const auto &move = static_cast<const CorrectPlayerMovePredictionPacket &>(packet);
        if (move.mPredictionType != PredictionType::Player) {
            return;
        }
        const MotionVector feet{move.mPosition.x, move.mPosition.y - kPlayerEyeHeight, move.mPosition.z};
        const auto velocity = motionVector(move.mDelta);
        state.correct(static_cast<int64_t>(move.mTick), feet, &velocity, move.mOnGround, false);
        break;
    }
    case MinecraftPacketIds::SetActorMotion: {
        const auto &push = static_cast<const SetActorMotionPacket &>(packet);
        if (push.mRuntimeActorId == player.runtimeId && finite(motionVector(push.mMotion))) {
            state.motion.knockback(motionVector(push.mMotion));
        }
        break;
    }
    case MinecraftPacketIds::UpdateAttributes: {
        const auto &attributes = static_cast<const UpdateAttributesPacket &>(packet);
        if (static_cast<uint64_t>(attributes.mRuntimeActorId) != player.runtimeId) {
            return;
        }
        for (const auto &attribute : attributes.mAttributes) {
            if (attribute.mName == "minecraft:movement") {
                state.motion.setMovementSpeed(attribute.mValue, attribute.mDefaultValue);
            }
        }
        break;
    }
    case MinecraftPacketIds::SetActorData: {
        const auto &data = static_cast<const SetActorDataPacket &>(packet);
        if (static_cast<uint64_t>(data.mRuntimeActorId) != player.runtimeId) {
            return;
        }
        for (const auto &entry : data.mMetadata.mEntries) {
            if (entry.mId == 0) {
                const auto flags = static_cast<uint64_t>(entry.mLongValue);
                state.motion.setServerSprint((flags >> 3) & 1);
                state.motion.setImmobile((flags >> 16) & 1);
                state.motion.setGravity((flags >> 49) & 1);
            } else if (entry.mId == 38 && entry.mFormat == EntityDataFormat::Float && entry.mFloatValue != 1.0f) {
                state.stop("Navigation does not support a scaled player hitbox.");
            }
        }
        break;
    }
    default:
        break;
    }
}

}
