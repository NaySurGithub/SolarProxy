#include "solar/game/pathfinding/PathfindController.h"

#include "solar/game/pathfinding/CoarseRoute.h"
#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/WaypointStore.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <chrono>
#include <limits>
#include <set>
#include <utility>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

Position feet(const PlayerState &player) {
    const auto p = player.feetPosition();
    return {p.x, p.y, p.z};
}
Position feet(const Entity &entity) {
    const auto p = entity.feetPosition();
    return {p.x, p.y, p.z};
}
Position eye(Position p) {
    p.y += kPlayerEyeHeight;
    return p;
}
MotionVector motion(const Position &p) {
    return {float(p.x), float(p.y), float(p.z)};
}
double squaredDistance(const Position &a, const Position &b) {
    const double x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}
std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}
std::string blockName(std::string text) {
    text = lower(std::move(text));
    if (text.find(':') == std::string::npos) {
        text = "minecraft:" + text;
    }
    return text;
}

constexpr int kTargetScanRadius = 32;

bool treeTrunk(const std::string &name) {
    const auto block = blockName(name);
    const auto endsWith = [&](const std::string &suffix) {
        return block.size() >= suffix.size() && block.compare(block.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    return endsWith("_log") || endsWith("_stem") || block == "minecraft:log" || block == "minecraft:log2";
}
bool validPosition(const Position &p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
           std::abs(p.x) <= 30000000.0 && std::abs(p.z) <= 30000000.0 && std::abs(p.y) <= 1000000.0;
}
bool knownPosition(const BlockWorld &blocks, const Position &p) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    return blocks.isLoaded(x, y - 1, z) && blocks.isLoaded(x, y, z) && blocks.isLoaded(x, y + 1, z);
}
bool frontierMarginLoaded(const BlockWorld &blocks, const Position &p) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y)), z = int(std::floor(p.z));
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 2; ++dy) {
                if (!blocks.isLoaded(x + dx, y + dy, z + dz)) return false;
            }
        }
    }
    return true;
}
std::optional<Position> waypoint(ModuleContext &context, const std::string &name) {
    for (const auto &entry : context.waypoints().entries()) {
        if (entry.server == context.serverAddress() && entry.dimension == context.world().player().dimensionId &&
            lower(entry.name) == lower(name)) {
            auto result = entry.position;
            result.y -= kPlayerEyeHeight;
            return result;
        }
    }
    return std::nullopt;
}
const Entity *followTarget(ModuleContext &context, const std::string &name, std::optional<uint64_t> id) {
    const bool nearest = name.empty() || lower(name) == "nearest";
    if (nearest && id) {
        const auto *entity = context.world().entity(*id);
        if (entity && entity->isPlayer() && (!entity->health || *entity->health > 0.0f)) {
            return entity;
        }
    }
    const Entity *best = nullptr;
    double distance = std::numeric_limits<double>::max();
    for (const auto &[runtimeId, entity] : context.world().entities()) {
        if (!entity.isPlayer() || runtimeId == context.world().player().runtimeId ||
            (entity.health && *entity.health <= 0.0f) || (!nearest && lower(entity.name) != lower(name))) {
            continue;
        }
        const double candidate = squaredDistance(feet(context.world().player()), feet(entity));
        if (candidate < distance) {
            best = &entity;
            distance = candidate;
        }
    }
    return best;
}
bool protectedBlock(const PathOptions &options, const std::string &name) {
    return std::any_of(options.protectedBlocks.begin(), options.protectedBlocks.end(), [&](const auto &entry) {
        return blockName(entry) == blockName(name);
    });
}

bool miningReach(const NavigationWorld &terrain, const MotionVector &eye, const BlockPos &target,
                 const PathChanges &changes = {}) {
    const auto aim = terrain.aim(eye, target, changes);
    return aim && aim->distance <= 4.5f;
}
}

struct PathfindController::State {
    struct MineCandidate {
        BlockPos block;
        Position position;
    };
    struct Acknowledgement {
        std::optional<InteractionResult> result;
    };

    PathfindState state = PathfindState::Idle;
    std::string detail = "Idle";
    PathfindRequest request;
    PathfindControllerOptions options;
    int dimension = 0;
    uint64_t playerId = 0;
    std::string server;
    Position origin;
    Position lastProgress;
    std::optional<Position> destination;
    std::optional<Position> routeDestination;
    bool partialRoute = false;
    std::optional<Position> lastFollowTarget;
    std::optional<uint64_t> followId;
    std::vector<Position> patrol;
    size_t patrolIndex = 0;
    bool directionalExplore = false;
    bool ownsPath = false;
    uint64_t pathGeneration = 0;
    uint64_t interactionId = 0;
    std::shared_ptr<Acknowledgement> acknowledgement;
    std::vector<MineCandidate> mineCandidates;
    bool collecting = false;
    std::set<uint64_t> triedItems;
    size_t mineIndex = 0;
    uint64_t mineRevision = std::numeric_limits<uint64_t>::max();
    Clock::time_point progressAt = Clock::now();
    Clock::time_point waitingAt = Clock::now();
    Clock::time_point nextPlanAt = Clock::now();

    bool active() const {
        return state == PathfindState::Searching || state == PathfindState::Moving ||
               state == PathfindState::Waiting || state == PathfindState::Mining || state == PathfindState::Paused;
    }
    bool inRange(const Position &p) const {
        return validPosition(p) && squaredDistance(origin, p) <= options.maximumDistance * options.maximumDistance;
    }
    std::chrono::milliseconds miningTimeout() const {
        const int64_t ticks = int64_t(std::max(0, options.path.maximumBreakTicks)) +
                              int64_t(std::max(0, options.path.acknowledgementTicks));
        return std::max(std::chrono::duration_cast<std::chrono::milliseconds>(options.stuckTimeout),
                        std::chrono::milliseconds{ticks * 50});
    }
    bool ownsCurrentPath(ModuleContext &context) const {
        return ownsPath && pathGeneration == context.teleporter().pathGeneration() &&
               context.teleporter().pathStatus() != PathExecutionStatus::Idle;
    }
    void release(ModuleContext &context) {
        acknowledgement.reset();
        if (interactionId) {
            context.interactor().cancelOwned(interactionId);
            interactionId = 0;
        }
        if (ownsPath) {
            if (ownsCurrentPath(context)) {
                context.teleporter().stopPath();
                context.teleporter().setPathPauseOnManualInput(false);
            }
            ownsPath = false;
        }
        routeDestination.reset();
        partialRoute = false;
    }
    void fail(ModuleContext &context, const std::string &reason) {
        release(context);
        state = PathfindState::Failed;
        detail = reason;
    }
    void arrive(ModuleContext &context, const std::string &reason) {
        release(context);
        state = PathfindState::Arrived;
        detail = reason;
    }
    void wait(ModuleContext &context, const std::string &reason) {
        if (ownsPath) {
            if (ownsCurrentPath(context)) {
                context.teleporter().stopPath();
            }
            ownsPath = false;
        }
        routeDestination.reset();
        if (state != PathfindState::Waiting) {
            waitingAt = Clock::now();
        }
        state = PathfindState::Waiting;
        detail = reason;
        nextPlanAt = Clock::now() + options.repathInterval;
    }
    bool launch(ModuleContext &context, const Position &goal) {
        if (!inRange(goal)) {
            fail(context, "Destination exceeds the maximum distance");
            return false;
        }
        if (context.teleporter().tweening() || context.teleporter().pathActive() || context.interactor().busy()) {
            fail(context, "Another movement or block interaction is active");
            return false;
        }
        Position segment = goal;
        partialRoute = false;
        if (!knownPosition(context.blocks(), goal)) {
            NavigationWorld terrain(context.blocks());
            const Position current = feet(context.world().player());
            const auto route = CoarseRoute::find(terrain, motion(current), motion(goal), options.path);
            bool frontier = false;
            for (auto it = route.waypoints.rbegin(); it != route.waypoints.rend(); ++it) {
                const Position candidate{it->x, it->y, it->z};
                if (inRange(candidate) && frontierMarginLoaded(context.blocks(), candidate) && terrain.safe(*it, false) &&
                    squaredDistance(current, candidate) >= 1.0 &&
                    squaredDistance(candidate, goal) + 0.25 < squaredDistance(current, goal)) {
                    segment = candidate;
                    frontier = true;
                    break;
                }
            }
            if (!frontier) {
                wait(context, "Waiting at the chunk frontier for streamed terrain");
                return false;
            }
            partialRoute = true;
        }
        auto routeOptions = options.path;
        routeOptions.quietFailures = continuous();
        if (miningMode(request.mode) && mineIndex < mineCandidates.size()) {
            const auto target = mineCandidates[mineIndex].block;
            routeOptions.reservedBlocks.push_back(target);
        }
        if (!context.teleporter().startPath(eye(segment), routeOptions)) {
            fail(context, "Navigation could not start");
            return false;
        }
        context.teleporter().setPathPauseOnManualInput(options.pauseOnManualInput);
        ownsPath = true;
        pathGeneration = context.teleporter().pathGeneration();
        routeDestination = segment;
        const bool continuingFollow = request.mode == PathfindMode::Follow &&
                                      (state == PathfindState::Searching || state == PathfindState::Moving);
        state = PathfindState::Searching;
        detail = partialRoute ? "Finding a route to the loaded chunk frontier" : "Finding a route";
        if (!continuingFollow) {
            lastProgress = feet(context.world().player());
            progressAt = Clock::now();
        }
        nextPlanAt = Clock::now() + options.repathInterval;
        return true;
    }

    void collectMineCandidates(ModuleContext &context) {
        mineCandidates.clear();
        mineIndex = 0;
        mineRevision = context.blocks().revision();
        NavigationWorld terrain(context.blocks());
        std::vector<BlockPos> blocks;
        if (request.hasCoordinates) {
            blocks.push_back(request.block);
        } else {
            const auto wanted = blockName(request.target);
            const bool chopping = request.mode == PathfindMode::Chop;
            const auto p = feet(context.world().player());
            const Vector3f centre{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
            blocks = context.blocks().find(centre, kTargetScanRadius, [&](const BlockState &state) {
                return chopping ? treeTrunk(state.name) : blockName(state.name) == wanted;
            });
            blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [&](const BlockPos &block) {
                return !inRange({block.x + 0.5, block.y + 0.5, block.z + 0.5});
            }), blocks.end());
            std::sort(blocks.begin(), blocks.end(), [&](const BlockPos &a, const BlockPos &b) {
                return squaredDistance(p, {a.x + 0.5, a.y + 0.5, a.z + 0.5}) <
                       squaredDistance(p, {b.x + 0.5, b.y + 0.5, b.z + 0.5});
            });
        }
        const Position current = feet(context.world().player());
        const auto append = [&](const BlockPos &block, const Position &position) {
            const bool duplicate = std::any_of(mineCandidates.begin(), mineCandidates.end(), [&](const auto &entry) {
                return entry.block == block && squaredDistance(entry.position, position) < 0.000001;
            });
            if (!duplicate && mineCandidates.size() < 64) {
                mineCandidates.push_back({block, position});
            }
        };
        for (const auto &block : blocks) {
            const auto lookup = context.blocks().blockAt(block.x, block.y, block.z);
            if (!lookup.found() || !lookup.state || terrain.air(block) || !terrain.breakable(block) ||
                protectedBlock(options.path, lookup.state->name) ||
                !inRange({block.x + 0.5, block.y + 0.5, block.z + 0.5})) {
                continue;
            }
            const bool standingOnTarget = std::abs(current.x - (block.x + 0.5)) < 0.8 &&
                                          std::abs(current.z - (block.z + 0.5)) < 0.8 && current.y >= block.y + 0.9 &&
                                          current.y <= block.y + 1.5;
            if (!standingOnTarget && terrain.safe(motion(current), false) &&
                miningReach(terrain, motion(eye(current)), block)) {
                append(block, current);
            }
            for (const auto &[dx, dz] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
                for (int dy = -3; dy <= 2; ++dy) {
                    auto candidate = context.teleporter().standPosition({block.x + dx, block.y + dy, block.z + dz});
                    if (candidate && miningReach(terrain, motion(*candidate), block)) {
                        candidate->y -= kPlayerEyeHeight;
                        if (inRange(*candidate)) {
                            append(block, *candidate);
                        }
                    }

                    const Position carved{block.x + dx + 0.5, double(block.y + dy), block.z + dz + 0.5};
                    if (!options.path.allowBreaking || !inRange(carved) || !terrain.safe(motion(carved), false)) {
                        continue;
                    }
                    PathChanges changes;
                    bool carveable = true;
                    for (const auto &obstruction : terrain.blockers(motion(carved), false)) {
                        const auto name = terrain.blockName(obstruction);
                        if (obstruction == block || !name ||
                            protectedBlock(options.path, *name) || !terrain.breakable(obstruction)) {
                            carveable = false;
                            break;
                        }
                        changes.push_back({obstruction, false});
                    }
                    if (carveable && terrain.clear(motion(carved), false, changes) &&
                        terrain.supported(motion(carved), changes) &&
                        miningReach(terrain, motion(eye(carved)), block, changes)) {
                        append(block, carved);
                    }
                }
            }
            if (mineCandidates.size() >= 64) {
                break;
            }
        }
        std::stable_sort(mineCandidates.begin(), mineCandidates.end(), [&](const auto &a, const auto &b) {
            return squaredDistance(current, a.position) < squaredDistance(current, b.position);
        });
        if (mineCandidates.size() > 64) {
            mineCandidates.resize(64);
        }
    }
    void planMine(ModuleContext &context) {
        if (mineCandidates.empty() && mineRevision != context.blocks().revision()) {
            collectMineCandidates(context);
        }
        if (mineCandidates.empty()) {
            if (request.hasCoordinates && context.blocks().isLoaded(request.block.x, request.block.y, request.block.z)) {
                fail(context, "The target cannot be mined from a safe adjacent position");
            } else {
                wait(context, "Waiting for a loaded, reachable mining target");
            }
            return;
        }
        destination = mineCandidates[mineIndex].position;
        const auto &player = context.world().player();
        NavigationWorld terrain(context.blocks());
        if (squaredDistance(*destination, feet(player)) < 0.3 * 0.3 ||
            (player.onGround && miningReach(terrain, motion(eye(feet(player))), mineCandidates[mineIndex].block))) {
            beginMining(context);
            return;
        }
        launch(context, *destination);
    }
    std::optional<Position> nearestItem(ModuleContext &context) {
        constexpr double kPickupRadius = 8.0;
        const Position current = feet(context.world().player());
        std::optional<Position> best;
        uint64_t bestId = 0;
        double bestDistance = kPickupRadius * kPickupRadius;
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (entity.identifier != "minecraft:item" || triedItems.count(runtimeId)) continue;
            const auto at = entity.feetPosition();
            const Position position{at.x, at.y, at.z};
            const double distance = squaredDistance(current, position);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = position;
                bestId = runtimeId;
            }
        }
        if (best) triedItems.insert(bestId);
        return best;
    }
    bool continuous() const {
        return request.mode == PathfindMode::Chop || (request.mode == PathfindMode::Mine && !request.hasCoordinates);
    }
    void nextTarget(ModuleContext &context) {
        if (ownsPath) {
            if (ownsCurrentPath(context)) context.teleporter().stopPath();
            ownsPath = false;
        }
        if (const auto item = nearestItem(context)) {
            collecting = true;
            destination = *item;
            state = PathfindState::Searching;
            detail = "Picking up dropped items";
            launch(context, *item);
            return;
        }
        collecting = false;
        collectMineCandidates(context);
        planMine(context);
    }
    void beginMining(ModuleContext &context) {
        if (context.interactor().busy()) {
            if (continuous()) wait(context, "Waiting for another block interaction to finish");
            else fail(context, "Another block interaction is active");
            return;
        }
        const auto block = mineCandidates[mineIndex].block;
        const auto lookup = context.blocks().blockAt(block.x, block.y, block.z);
        NavigationWorld terrain(context.blocks());
        if (!lookup.found() || !lookup.state || protectedBlock(options.path, lookup.state->name) ||
            !terrain.breakable(block) || !miningReach(terrain, motion(eye(feet(context.world().player()))), block)) {
            if (continuous()) nextTarget(context);
            else fail(context, "Mining target changed or is out of reach");
            return;
        }
        acknowledgement = std::make_shared<Acknowledgement>();
        std::weak_ptr<Acknowledgement> weak = acknowledgement;
        interactionId = context.interactor().breakBlockOwned(
            block,
            [weak](InteractionResult result) {
                if (const auto current = weak.lock()) {
                    current->result = result;
                }
            },
            options.path.toolPolicy);
        state = PathfindState::Mining;
        detail = "Mining; waiting for server acknowledgement";
        progressAt = Clock::now();
    }

    std::optional<Position> exploreSurface(ModuleContext &context, double x, double z, double aroundY) const {
        NavigationWorld terrain(context.blocks());
        const int bx = int(std::floor(x)), bz = int(std::floor(z));
        auto levels = terrain.surfaces(bx, bz, float(aroundY - 16.0), float(aroundY + 16.0));
        std::stable_sort(levels.begin(), levels.end(), [&](float a, float b) {
            return std::abs(a - aroundY) < std::abs(b - aroundY);
        });
        for (const float y : levels) {
            const Position candidate{x, y, z};
            if (inRange(candidate) && frontierMarginLoaded(context.blocks(), candidate) && terrain.safe(motion(candidate), false)) {
                return candidate;
            }
        }
        return std::nullopt;
    }
    void planExplore(ModuleContext &context) {
        const Position current = feet(context.world().player());
        Position goal = *destination;
        const double dx = goal.x - current.x, dz = goal.z - current.z;
        const double remaining = std::hypot(dx, dz);
        if (directionalExplore && remaining <= options.path.arrivalTolerance) {
            NavigationWorld terrain(context.blocks());
            const auto &player = context.world().player();
            const double speedSquared = double(player.velocity.x) * player.velocity.x +
                                        double(player.velocity.y) * player.velocity.y +
                                        double(player.velocity.z) * player.velocity.z;
            if (terrain.safe(motion(current), false) && terrain.supported(motion(current)) &&
                speedSquared <= double(options.path.stopSpeed) * options.path.stopSpeed) {
                arrive(context, "Exploration destination reached");
                return;
            }
        }
        std::optional<Position> frontier;
        const double span = std::min(remaining, 24.0);
        for (double step = std::min(2.0, span); step <= span + 0.001; step += 2.0) {
            const double ratio = remaining > 0.001 ? std::min(step, remaining) / remaining : 1.0;
            const double x = current.x + dx * ratio, z = current.z + dz * ratio;
            auto candidate = exploreSurface(context, x, z, current.y);
            if (!candidate) {
                break;
            }
            frontier = candidate;
        }
        if (remaining <= 24.0 && knownPosition(context.blocks(), goal) && !directionalExplore) {
            launch(context, goal);
            return;
        }
        if (!frontier || squaredDistance(current, *frontier) < 0.8 * 0.8) {
            wait(context, "Waiting at the chunk frontier for streamed terrain");
            return;
        }
        launch(context, *frontier);
    }
    void planFollow(ModuleContext &context) {
        const auto *target = followTarget(context, request.target, followId);
        if (!target) {
            wait(context, "Waiting for the followed player");
            return;
        }
        followId = target->runtimeId;
        const Position goal = feet(*target), current = feet(context.world().player());
        destination = goal;
        if (!inRange(goal)) {
            fail(context, "Followed player exceeded the maximum distance");
            return;
        }
        const double band = state == PathfindState::Waiting ? options.followDistance * 1.5 : options.followDistance;
        const double followSquared = band * band;
        if (squaredDistance(current, goal) <= followSquared) {
            wait(context, "Within follow distance");
            waitingAt = Clock::now();
            lastFollowTarget = goal;
            return;
        }
        if (ownsPath && lastFollowTarget && squaredDistance(*lastFollowTarget, goal) <= 2.5 * 2.5) {
            return;
        }
        if (ownsPath) {
            if (!ownsCurrentPath(context)) {
                ownsPath = false;
                fail(context, "Navigation was replaced by another task");
                return;
            }
            context.teleporter().stopPath();
            ownsPath = false;
        }
        const double distance = std::sqrt(squaredDistance(current, goal));
        const double factor = std::max(0.0, (distance - options.followDistance * 0.8) / distance);
        Position approach{current.x + (goal.x - current.x) * factor, goal.y,
                          current.z + (goal.z - current.z) * factor};
        lastFollowTarget = goal;
        launch(context, approach);
    }
    void plan(ModuleContext &context) {
        nextPlanAt = Clock::now() + options.repathInterval;
        switch (request.mode) {
        case PathfindMode::Mine:
        case PathfindMode::Chop: planMine(context); break;
        case PathfindMode::Explore: planExplore(context); break;
        case PathfindMode::Follow: planFollow(context); break;
        case PathfindMode::GoTo: launch(context, *destination); break;
        case PathfindMode::Patrol:
            destination = patrol[patrolIndex];
            launch(context, *destination);
            break;
        }
    }
    void routeArrived(ModuleContext &context) {
        const bool reachedFrontier = partialRoute;
        const bool exploredCoordinate = request.mode == PathfindMode::Explore && !directionalExplore &&
                                        routeDestination && destination &&
                                        squaredDistance(*routeDestination, *destination) < 0.000001;
        ownsPath = false;
        routeDestination.reset();
        partialRoute = false;
        if (reachedFrontier) {
            wait(context, "Reached the chunk frontier; waiting for streamed terrain");
            nextPlanAt = Clock::now();
            return;
        }
        switch (request.mode) {
        case PathfindMode::Mine:
        case PathfindMode::Chop:
            if (collecting) {
                collecting = false;
                nextTarget(context);
            } else {
                beginMining(context);
            }
            break;
        case PathfindMode::Follow: wait(context, "Within follow distance"); break;
        case PathfindMode::Explore:
            if (exploredCoordinate) arrive(context, "Exploration destination reached");
            else planExplore(context);
            break;
        case PathfindMode::GoTo: arrive(context, "Destination reached"); break;
        case PathfindMode::Patrol:
            ++patrolIndex;
            if (patrolIndex == patrol.size()) {
                if (!options.patrolLoop) {
                    arrive(context, "Patrol completed");
                    return;
                }
                patrolIndex = 0;
            }
            destination = patrol[patrolIndex];
            wait(context, "Continuing patrol");
            break;
        }
    }
};

PathfindController::PathfindController() : state_(std::make_unique<State>()) {}
PathfindController::~PathfindController() = default;

bool PathfindController::start(ModuleContext &context, const PathfindRequest &request,
                               const PathfindControllerOptions &options, std::string &error) {
    error.clear();
    const auto &player = context.world().player();
    if (!player.initialized || !player.runtimeId || !std::isfinite(player.health) || player.health <= 0.0f ||
        !validPosition(feet(player)) || player.dimensionId < 0 || player.dimensionId > 2) {
        error = "Pathfind needs an initialized, living player";
        return false;
    }
    if (context.blocks().dimension() != player.dimensionId) {
        error = "Waiting for the current dimension's terrain";
        return false;
    }
    if (!std::isfinite(options.maximumDistance) || options.maximumDistance <= 0.0 || options.maximumDistance > 30000000.0 ||
        !std::isfinite(options.followDistance) || options.followDistance <= 0.0 ||
        options.repathInterval.count() <= 0 || options.stuckTimeout.count() <= 0) {
        error = "Pathfind settings must contain finite positive distances and timeouts";
        return false;
    }
    if ((context.teleporter().tweening() && !state_->ownsCurrentPath(context)) ||
        (context.teleporter().pathActive() && !state_->ownsCurrentPath(context)) ||
        context.interactor().busyExceptOwned(state_->interactionId)) {
        error = "Another movement or block interaction is active";
        return false;
    }
    auto next = std::make_unique<State>();
    next->request = request;
    next->options = options;
    next->dimension = player.dimensionId;
    next->playerId = player.runtimeId;
    next->server = context.serverAddress();
    next->origin = feet(player);
    next->lastProgress = next->origin;
    next->state = PathfindState::Waiting;
    if (request.hasCoordinates && !validPosition(request.destination)) {
        error = "Destination must contain finite, valid world coordinates";
        return false;
    }
    auto validateGoal = [&](const Position &p) {
        if (!validPosition(p)) {
            error = "Destination must contain finite, valid world coordinates";
        } else if (!next->inRange(p)) {
            error = "Destination exceeds the maximum distance";
        }
        return error.empty();
    };
    switch (request.mode) {
    case PathfindMode::GoTo:
        if (request.hasCoordinates) {
            next->destination = request.destination;
        } else {
            next->destination = waypoint(context, request.target);
            if (!next->destination) {
                error = "Waypoint not found on this server and dimension";
                return false;
            }
        }
        if (!validateGoal(*next->destination)) return false;
        break;
    case PathfindMode::Patrol:
        if (request.waypoints.empty()) {
            error = "Patrol needs an ordered waypoint list";
            return false;
        }
        for (const auto &name : request.waypoints) {
            auto p = waypoint(context, name);
            if (!p) {
                error = "Patrol waypoint not found on this server and dimension: " + name;
                return false;
            }
            if (!validateGoal(*p)) return false;
            next->patrol.push_back(*p);
        }
        next->destination = next->patrol.front();
        break;
    case PathfindMode::Chop:
        if (!options.path.allowBreaking) {
            error = "Chop requires Allow breaking to be enabled";
            return false;
        }
        break;
    case PathfindMode::Mine:
        if (!options.path.allowBreaking) {
            error = "Mine requires Allow breaking to be enabled";
            return false;
        }
        if (request.hasCoordinates) {
            const Position target{request.block.x + 0.5, request.block.y + 0.5, request.block.z + 0.5};
            if (!validateGoal(target)) return false;
            const auto lookup = context.blocks().blockAt(request.block.x, request.block.y, request.block.z);
            if (lookup.found() && lookup.state && protectedBlock(options.path, lookup.state->name)) {
                error = "Mining target is a protected block";
                return false;
            }
        } else if (request.target.empty() || protectedBlock(options.path, request.target)) {
            error = request.target.empty() ? "Mine needs block coordinates or a block identifier" : "Mining target is a protected block";
            return false;
        }
        break;
    case PathfindMode::Follow:
        if (const auto *target = followTarget(context, request.target, std::nullopt)) {
            if (!validateGoal(feet(*target))) return false;
        }
        break;
    case PathfindMode::Explore:
        if (request.hasCoordinates) {
            next->destination = request.destination;
        } else {
            Position p = next->origin;
            const auto direction = lower(request.target);
            const double span = options.maximumDistance * 0.9;
            if (direction == "north") p.z -= span;
            else if (direction == "south") p.z += span;
            else if (direction == "east") p.x += span;
            else if (direction == "west") p.x -= span;
            else {
                error = "Explore needs coordinates or north, south, east, west";
                return false;
            }
            next->directionalExplore = true;
            next->destination = p;
        }
        if (!validateGoal(*next->destination)) return false;
        break;
    }
    state_->release(context);
    state_ = std::move(next);
    state_->plan(context);
    if (state_->state == PathfindState::Failed) {
        error = state_->detail;
        return false;
    }
    return true;
}

void PathfindController::tick(ModuleContext &context) {
    auto &task = *state_;
    if (!task.active()) return;
    const auto &player = context.world().player();
    if (!player.initialized || !std::isfinite(player.health) || player.health <= 0.0f || !validPosition(feet(player)) ||
        player.runtimeId != task.playerId ||
        player.dimensionId != task.dimension || context.blocks().dimension() != task.dimension ||
        context.serverAddress() != task.server) {
        task.fail(context, "World, dimension, or player changed");
        return;
    }
    if (task.state == PathfindState::Paused) return;
    const auto now = Clock::now();
    if (task.ownsPath && !task.ownsCurrentPath(context)) {
        task.ownsPath = false;
        task.fail(context, "Navigation was replaced by another task");
        return;
    }
    if (task.state == PathfindState::Mining) {
        if (task.acknowledgement && task.acknowledgement->result) {
            const auto result = *task.acknowledgement->result;
            task.interactionId = 0;
            if (task.continuous()) task.nextTarget(context);
            else if (result == InteractionResult::Done) task.arrive(context, "Block mined and acknowledged by server");
            else task.fail(context, "Mining failed or was not acknowledged by server");
        } else if (now - task.progressAt > task.miningTimeout()) {
            if (task.continuous()) task.nextTarget(context);
            else task.fail(context, "Mining or server acknowledgement timed out");
        }
        return;
    }
    const auto executionBeforeFollow = task.ownsPath ? context.teleporter().pathStatus() : PathExecutionStatus::Idle;
    if (task.request.mode == PathfindMode::Follow && now >= task.nextPlanAt &&
        (!task.ownsPath || executionBeforeFollow == PathExecutionStatus::Searching ||
         executionBeforeFollow == PathExecutionStatus::Moving)) {
        task.nextPlanAt = now + task.options.repathInterval;
        task.planFollow(context);
        if (!task.active()) return;
    }
    if (task.ownsPath) {
        const auto execution = context.teleporter().pathStatus();
        if (execution == PathExecutionStatus::Arrived) {
            task.routeArrived(context);
            return;
        }
        if (execution == PathExecutionStatus::Failed) {
            task.ownsPath = false;
            if (miningMode(task.request.mode) && ++task.mineIndex < task.mineCandidates.size()) {
                task.planMine(context);
            } else if (task.continuous()) {
                task.nextTarget(context);
            } else {
                task.fail(context, context.teleporter().pathDetail().empty() ? "No safe route to destination" : context.teleporter().pathDetail());
            }
            return;
        }
        if (execution == PathExecutionStatus::Cancelled || execution == PathExecutionStatus::Idle) {
            const std::string reason = context.teleporter().pathDetail();
            if (execution == PathExecutionStatus::Cancelled &&
                (reason.find("Paused:") == 0 || reason.find("manual movement") != std::string::npos ||
                 reason.find("riding a vehicle") != std::string::npos)) {
                pause(context, reason);
                return;
            }
            task.ownsPath = false;
            if (task.continuous()) task.nextTarget(context);
            else task.fail(context, "Navigation was interrupted");
            return;
        }
        task.state = execution == PathExecutionStatus::Searching ? PathfindState::Searching : PathfindState::Moving;
        task.detail = context.teleporter().pathDetail();
        const Position current = feet(player);
        if (squaredDistance(current, task.lastProgress) > 0.25 * 0.25) {
            task.lastProgress = current;
            task.progressAt = now;
        } else if (now - task.progressAt > (context.teleporter().pathBreaking()
                                              ? task.miningTimeout()
                                              : std::chrono::duration_cast<std::chrono::milliseconds>(task.options.stuckTimeout))) {
            if (task.continuous()) task.nextTarget(context);
            else task.fail(context, "Navigation made no progress before the stuck timeout");
        }
        return;
    }
    if (task.state == PathfindState::Waiting) {
        if (now - task.waitingAt > task.options.stuckTimeout && !task.continuous()) {
            task.fail(context, "Timed out waiting: " + task.detail);
        } else if (now >= task.nextPlanAt) {
            task.plan(context);
        }
    }
}

void PathfindController::onInput(ModuleContext &context, const PlayerAuthInputPacket &) {
    if (state_->active() && state_->state != PathfindState::Paused && state_->options.pauseOnManualInput &&
        context.teleporter().pathManualInput()) {
        pause(context, "Paused by manual movement; use resume to continue");
    }
}
void PathfindController::onWorldReset(ModuleContext &context) {
    if (state_->active()) state_->fail(context, "World reset; start a new path in the current world");
}
void PathfindController::pause(ModuleContext &context, const std::string &reason) {
    if (!state_->active() || state_->state == PathfindState::Paused) return;
    state_->release(context);
    state_->state = PathfindState::Paused;
    state_->detail = reason;
}
bool PathfindController::resume(ModuleContext &context, std::string &error) {
    error.clear();
    if (state_->state != PathfindState::Paused) {
        error = "Pathfind is not paused";
        return false;
    }
    const auto &player = context.world().player();
    if (!player.initialized || !std::isfinite(player.health) || player.health <= 0.0f || !validPosition(feet(player)) ||
        player.runtimeId != state_->playerId ||
        player.dimensionId != state_->dimension || context.blocks().dimension() != state_->dimension ||
        context.serverAddress() != state_->server) {
        error = "World, dimension, or player changed; start a new path";
        state_->fail(context, error);
        return false;
    }
    if (context.teleporter().tweening() || context.teleporter().pathActive() || context.interactor().busy()) {
        error = "Another movement or block interaction is active";
        return false;
    }
    state_->waitingAt = Clock::now();
    state_->progressAt = Clock::now();
    state_->state = PathfindState::Waiting;
    state_->plan(context);
    if (state_->state == PathfindState::Failed) {
        error = state_->detail;
        return false;
    }
    return true;
}
void PathfindController::stop(ModuleContext &context, const std::string &reason) {
    state_->release(context);
    state_->state = PathfindState::Idle;
    state_->detail = reason;
    state_->destination.reset();
}
PathfindState PathfindController::state() const { return state_->state; }
std::string PathfindController::status() const {
    switch (state_->state) {
    case PathfindState::Idle: return "Idle";
    case PathfindState::Searching: return "Searching";
    case PathfindState::Moving: return "Moving";
    case PathfindState::Waiting: return "Waiting";
    case PathfindState::Mining: return "Mining";
    case PathfindState::Paused: return "Paused";
    case PathfindState::Arrived: return "Arrived";
    case PathfindState::Failed: return "Failed";
    }
    return "Idle";
}
const std::string &PathfindController::detail() const { return state_->detail; }
std::optional<Position> PathfindController::destination() const { return state_->destination; }
std::optional<BlockPos> PathfindController::breakTarget(ModuleContext &context) const {
    if (!state_->active() || state_->state == PathfindState::Paused) return std::nullopt;
    if (state_->ownsCurrentPath(context)) {
        if (const auto block = context.teleporter().pathBreakTarget()) return block;
    }
    if (miningMode(state_->request.mode) && state_->mineIndex < state_->mineCandidates.size()) {
        const auto block = state_->mineCandidates[state_->mineIndex].block;
        NavigationWorld terrain(context.blocks());
        if (terrain.known(block) && !terrain.air(block)) return block;
    }
    return std::nullopt;
}
std::vector<Position> PathfindController::path(ModuleContext &context) const {
    return state_->ownsCurrentPath(context) ? context.teleporter().pathPoints() : std::vector<Position>{};
}
bool PathfindController::active() const { return state_->active(); }
}
