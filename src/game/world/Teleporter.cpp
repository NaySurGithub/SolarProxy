#include "solar/game/world/Teleporter.h"

#include "solar/core/ChatStyle.h"
#include "solar/game/pathfinding/CoarseRoute.h"
#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/pathfinding/PathExecutor.h"
#include "solar/game/pathfinding/PathfindSafety.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/CorrectPlayerMovePredictionPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/RespawnPacket.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <tuple>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kEyeHeight = 1.62;
constexpr double kPacketStep = 1.0;
constexpr int64_t kTicksPerStep = 3;
constexpr double kArriveDistance = 1.5;
constexpr double kMinimumTweenStep = 0.5;
constexpr double kMaximumTweenStep = 100.0;
constexpr double kMinimumTweenDelay = 0.01;
constexpr double kMaximumTweenDelay = 60.0;
constexpr int kSurfaceRadius = 4;
constexpr size_t kReachabilityChecks = 8;

const std::array<const char *, 7> kDangerousParts = {"lava",     "fire",        "cactus",     "magma",
                                                     "campfire", "powder_snow", "sweet_berry"};

std::string lower(const std::string &text) {
    std::string result;
    result.reserve(text.size());
    for (const unsigned char character : text) {
        result.push_back(static_cast<char>(std::tolower(character)));
    }
    return result;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::string withoutNamespace(const std::string &name) {
    const std::string prefix = "minecraft:";
    return name.compare(0, prefix.size(), prefix) == 0 ? name.substr(prefix.size()) : name;
}

bool isDangerous(const std::string &name) {
    const auto shortName = withoutNamespace(name);
    for (const char *part : kDangerousParts) {
        if (shortName.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool isSolidGround(const std::optional<std::string> &name) {
    return name && !passableBlock(name) && !liquidBlock(*name) && !isDangerous(*name);
}

bool finite(const Position &position) {
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
}

Position add(const Position &left, const Position &right) {
    return {left.x + right.x, left.y + right.y, left.z + right.z};
}

Position subtract(const Position &left, const Position &right) {
    return {left.x - right.x, left.y - right.y, left.z - right.z};
}

Position scale(const Position &value, double factor) {
    return {value.x * factor, value.y * factor, value.z * factor};
}

double lengthSquared(const Position &value) {
    return value.x * value.x + value.y * value.y + value.z * value.z;
}

double length(const Position &value) {
    return std::sqrt(lengthSquared(value));
}

Vector3f toVector(const Position &position) {
    return {static_cast<float>(position.x), static_cast<float>(position.y), static_cast<float>(position.z)};
}

Position fromVector(const Vector3f &vector) {
    return {vector.x, vector.y, vector.z};
}

Position aboveGround(const BlockPos &ground) {
    return {ground.x + 0.5, ground.y + 1 + kEyeHeight, ground.z + 0.5};
}

}

struct Teleporter::Tween {
    std::vector<Position> waypoints;
    size_t index = 0;
    Position destination;
    bool safe = false;
    double step = kDefaultTweenStep;
    std::chrono::duration<double> delay{kDefaultTweenDelay};
    Clock::time_point nextAt;
};

const std::vector<std::string> &teleportModeNames() {
    static const std::vector<std::string> names = {"normal", "tween", "safe_tween"};
    return names;
}

std::optional<TeleportMode> parseTeleportMode(const std::string &text) {
    const auto value = lower(trimmed(text));
    if (value == "normal") {
        return TeleportMode::Normal;
    }
    if (value == "tween") {
        return TeleportMode::Tween;
    }
    if (value == "safe_tween") {
        return TeleportMode::SafeTween;
    }
    return std::nullopt;
}

bool isTweenMode(TeleportMode mode) {
    return mode == TeleportMode::Tween || mode == TeleportMode::SafeTween;
}

Teleporter::Teleporter(ModuleContext &context, World &world, const BlockWorld &blocks)
    : context_(context), world_(world), blocks_(blocks),
      executor_(std::make_unique<PathExecutor>(context, world, blocks, wireTick_, clientTick_)) {
}

Teleporter::~Teleporter() = default;

bool Teleporter::observes(PacketDirection direction, MinecraftPacketIds id) {
    if (direction == PacketDirection::ClientToServer) {
        return id == MinecraftPacketIds::PlayerAuthInput;
    }
    return id == MinecraftPacketIds::StartGame || id == MinecraftPacketIds::ChangeDimension ||
           id == MinecraftPacketIds::Respawn || PathExecutor::observes(id);
}

void Teleporter::observe(PacketDirection direction, const Packet &packet) {
    if (direction != PacketDirection::ServerToClient) {
        return;
    }
    const auto id = packet.getId();
    if (id == MinecraftPacketIds::Respawn) {
        const auto &respawn = static_cast<const RespawnPacket &>(packet);
        if (respawn.mState != RespawnPacket::State::ServerReady ||
            (respawn.mRuntimeActorId != 0 && respawn.mRuntimeActorId != world_.player().runtimeId)) {
            return;
        }
    }
    if (id == MinecraftPacketIds::StartGame || id == MinecraftPacketIds::ChangeDimension ||
        id == MinecraftPacketIds::Respawn) {
        tween_.reset();
        executor_->reset();
        pathManualInput_ = false;
        if (id == MinecraftPacketIds::StartGame) {
            lastInput_.reset();
            wireTick_ = clientTick_ = 0;
            tickRebased_ = false;
        }
        return;
    }
    executor_->observe(packet);
}

bool Teleporter::interceptClient(Packet &packet, bool &rewritten) {
    if (packet.getId() != MinecraftPacketIds::PlayerAuthInput) {
        return false;
    }
    auto &input = static_cast<PlayerAuthInputPacket &>(packet);
    clientTick_ = input.mTick;
    lastInput_ = std::make_unique<PlayerAuthInputPacket>(input);
    const auto has = [&input](PlayerAuthInputData flag) {
        return input.hasInputFlag(static_cast<int32_t>(flag));
    };
    pathManualInput_ = std::abs(input.mRawMoveVectorX) > 0.001f || std::abs(input.mRawMoveVectorY) > 0.001f ||
                       std::abs(input.mMotionX) > 0.001f || std::abs(input.mMotionY) > 0.001f ||
                       has(PlayerAuthInputData::Up) || has(PlayerAuthInputData::Down) ||
                       has(PlayerAuthInputData::Left) || has(PlayerAuthInputData::Right) ||
                       has(PlayerAuthInputData::JumpDown) || has(PlayerAuthInputData::JumpCurrentRaw) ||
                       has(PlayerAuthInputData::SneakDown) || has(PlayerAuthInputData::SneakCurrentRaw);
    if (pathOwned_ && executor_->active() && ridingVehicle(input)) {
        executor_->cancel("Navigation cancelled while riding a vehicle.");
    }
    if (pathOwned_ && executor_->active()) {
        const auto conflict = pathfindMovementConflict(context_, pathController_);
        if (!conflict.empty()) {
            executor_->cancel("Paused: disable " + conflict + " before navigation.");
        }
    }
    if (pathOwned_ && pathPauseOnManualInput_ && pathManualInput_ && executor_->active()) {
        executor_->cancel("Navigation paused for manual movement.");
    }
    if (executor_->drive(input)) {
        rewritten = true;
        return false;
    }
    if (tickRebased_) {
        if (wireTick_ == std::numeric_limits<int64_t>::max()) {
            return true;
        }
        input.mTick = ++wireTick_;
        rewritten = true;
    } else {
        wireTick_ = input.mTick;
    }
    return false;
}

bool Teleporter::rewriteServer(Packet &packet) const {
    if (!tickRebased_) {
        return false;
    }
    const auto translate = [this](int64_t tick) {
        return std::max<int64_t>(0, clientTick_ - (wireTick_ - tick));
    };
    if (packet.getId() == MinecraftPacketIds::MovePlayer) {
        auto &move = static_cast<MovePlayerPacket &>(packet);
        if (static_cast<uint64_t>(move.mRuntimeActorId) != world_.player().runtimeId) {
            return false;
        }
        move.mTick = translate(move.mTick);
        return true;
    }
    if (packet.getId() == MinecraftPacketIds::CorrectPlayerMovePrediction) {
        auto &move = static_cast<CorrectPlayerMovePredictionPacket &>(packet);
        if (move.mPredictionType != PredictionType::Player) {
            return false;
        }
        move.mTick = translate(static_cast<int64_t>(move.mTick));
        return true;
    }
    return false;
}

PathOptions &Teleporter::pathOptions() {
    return pathOptions_;
}

bool Teleporter::startPath(const Position &eyeDestination, const PathOptions &options) {
    if (tweening() || context_.interactor().busy() || !finite(eyeDestination) ||
        (lastInput_ && ridingVehicle(*lastInput_))) {
        return false;
    }
    wireTick_ = std::max(wireTick_, world_.player().tick);
    if (!executor_->start(eyeDestination, options)) {
        return false;
    }
    pathOwned_ = true;
    pathController_ = options.controllerId;
    pathPauseOnManualInput_ = false;
    if (++pathGeneration_ == 0) {
        ++pathGeneration_;
    }
    pathManualInput_ = false;
    tickRebased_ = true;
    return true;
}

void Teleporter::stopPath() {
    if (pathOwned_) {
        executor_->cancel();
    }
}

bool Teleporter::pathActive() const {
    return pathOwned_ && executor_->active();
}

bool Teleporter::pathBreaking() const {
    return pathOwned_ && executor_->breaking();
}

uint64_t Teleporter::pathGeneration() const {
    return pathGeneration_;
}

PathExecutionStatus Teleporter::pathStatus() const {
    return pathOwned_ ? executor_->status() : PathExecutionStatus::Idle;
}

std::string Teleporter::pathDetail() const {
    return pathOwned_ ? executor_->detail() : std::string{};
}

std::vector<Position> Teleporter::pathPoints() const {
    return pathOwned_ ? executor_->points() : std::vector<Position>{};
}

bool Teleporter::pathManualInput() const {
    return pathManualInput_;
}

std::optional<BlockPos> Teleporter::pathBreakTarget() const {
    return pathOwned_ ? executor_->breakTarget() : std::nullopt;
}

void Teleporter::setPathPauseOnManualInput(bool pause) {
    pathPauseOnManualInput_ = pause;
}

void Teleporter::update() {
    executor_->update();
    advanceTween();
}

double Teleporter::tweenStep() const {
    return tweenStep_;
}

double Teleporter::tweenDelay() const {
    return tweenDelay_;
}

void Teleporter::setTween(double step, double delay) {
    tweenStep_ = std::clamp(step, kMinimumTweenStep, kMaximumTweenStep);
    tweenDelay_ = std::clamp(delay, kMinimumTweenDelay, kMaximumTweenDelay);
}

bool Teleporter::tweening() const {
    return tween_ != nullptr || executor_->active();
}

void Teleporter::cancelTween() {
    executor_->cancel();
    tween_.reset();
}

bool Teleporter::teleport(const Position &destination) {
    executor_->cancel();
    if (!finite(destination)) {
        return false;
    }
    return stepFlight(destination);
}

bool Teleporter::teleportWithMode(const Position &destination, TeleportMode mode) {
    if (isTweenMode(mode)) {
        return startTween(destination, mode == TeleportMode::SafeTween);
    }
    cancelTween();
    return teleport(destination);
}

bool Teleporter::reachable(const Position &destination) const {
    if (!finite(destination)) {
        return false;
    }
    const NavigationWorld terrain(blocks_);
    const auto feet = world_.player().feetPosition();
    const MotionVector start{feet.x, feet.y, feet.z};
    const MotionVector goal{static_cast<float>(destination.x), static_cast<float>(destination.y - kEyeHeight),
                            static_cast<float>(destination.z)};
    return CoarseRoute::find(terrain, start, goal, pathOptions_).reached;
}

bool Teleporter::lastTargetUnreachable() const {
    return unreachable_;
}

Position Teleporter::position() const {
    return fromVector(world_.player().position);
}

bool Teleporter::stepFlight(const Position &destination) {
    Position current = position();
    int64_t tick = std::max(wireTick_, world_.player().tick);
    bool sent = false;
    while (true) {
        const Position delta = subtract(destination, current);
        const double distance = length(delta);
        if (distance < kArriveDistance) {
            break;
        }
        const double step = std::min(kPacketStep, distance);
        const Position last = current;
        current = add(current, scale(delta, step / distance));
        tick += kTicksPerStep;
        auto input = syntheticInput(current);
        input->mTick = tick;
        input->mDelta = toVector(subtract(current, last));
        context_.sendToServer(*input);
        sent = true;
    }
    if (sent) {
        lastFlight_ = std::chrono::steady_clock::now();
        wireTick_ = tick;
        tickRebased_ = true;
    }
    placeClient(destination);
    return true;
}

void Teleporter::placeClient(const Position &destination) {
    const auto &player = world_.player();
    moveClient(destination, player.yaw, player.pitch, player.headYaw);
}

void Teleporter::moveClient(const Position &destination, float yaw, float pitch, float headYaw) {
    const auto &player = world_.player();
    MovePlayerPacket move;
    move.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
    move.mPosition = toVector(destination);
    move.mRotation = {pitch, yaw, headYaw};
    move.mMode = MovePlayerMode::Teleport;
    move.mOnGround = player.onGround;
    move.mTeleportationCause = MovePlayerTeleportationCause::Command;
    move.mTick = player.tick;
    context_.sendToPlayer(move);
    world_.setPlayerPosition(move.mPosition);
}

std::unique_ptr<PlayerAuthInputPacket> Teleporter::syntheticInput(const Position &position) const {
    const auto &player = world_.player();
    if (lastInput_) {
        auto input = std::make_unique<PlayerAuthInputPacket>(*lastInput_);
        removeInputFlag(*input, PlayerAuthInputData::PerformItemInteraction);
        removeInputFlag(*input, PlayerAuthInputData::PerformItemStackRequest);
        removeInputFlag(*input, PlayerAuthInputData::PerformBlockActions);
        input->mHasItemUseTransaction = false;
        input->mHasItemStackRequest = false;
        input->mPlayerActions.clear();
        input->mPosition = toVector(position);
        input->mDelta = toVector(subtract(position, fromVector(lastInput_->mPosition)));
        input->mTick = player.tick;
        return input;
    }
    auto input = std::make_unique<PlayerAuthInputPacket>();
    input->mRotation = {player.pitch, player.yaw, player.headYaw};
    input->mPosition = toVector(position);
    input->mInteractRotationX = player.pitch;
    input->mInteractRotationY = player.yaw;
    input->mTick = player.tick;
    return input;
}

bool Teleporter::startTween(const Position &destination, bool safe, bool checked) {
    cancelTween();
    pathOwned_ = false;
    pathPauseOnManualInput_ = false;
    if (safe) {
        if (!checked && !reachable(destination)) {
            unreachable_ = true;
            context_.message(chat::failure("Safe Tween cannot reach this destination from here."));
            return false;
        }
        wireTick_ = std::max(wireTick_, world_.player().tick);
        if (!executor_->start(destination, pathOptions_)) {
            context_.message(chat::failure("Safe Tween could not start navigation."));
            return false;
        }
        tickRebased_ = true;
        return true;
    }
    auto tween = std::make_unique<Tween>();
    tween->destination = destination;
    tween->safe = safe;
    tween->step = std::max(tweenStep_, kMinimumTweenStep);
    tween->delay = std::chrono::duration<double>(std::max(tweenDelay_, kMinimumTweenDelay));
    tween->waypoints = {destination};
    tween->nextAt = Clock::now();
    tween_ = std::move(tween);
    return true;
}

void Teleporter::advanceTween() {
    if (!tween_ || Clock::now() < tween_->nextAt) {
        return;
    }
    if (tween_->index >= tween_->waypoints.size()) {
        tween_.reset();
        return;
    }
    const Position current = position();
    const Position waypoint = tween_->waypoints[tween_->index];
    const Position delta = subtract(waypoint, current);
    const double distance = length(delta);
    Position next = waypoint;
    if (distance > tween_->step) {
        next = add(current, scale(delta, tween_->step / distance));
    }
    if (!teleport(next)) {
        tween_.reset();
        return;
    }
    if (distance <= tween_->step) {
        ++tween_->index;
    }
    if (tween_->index >= tween_->waypoints.size()) {
        tween_.reset();
        return;
    }
    tween_->nextAt = Clock::now() + std::chrono::duration_cast<Clock::duration>(tween_->delay);
}

std::optional<std::string> Teleporter::blockName(int x, int y, int z) const {
    return blockNameAt(blocks_, x, y, z);
}

bool Teleporter::safeGround(const BlockPos &ground) const {
    if (!isSolidGround(blockName(ground.x, ground.y, ground.z))) {
        return false;
    }
    return passableBlock(blockName(ground.x, ground.y + 1, ground.z)) &&
           passableBlock(blockName(ground.x, ground.y + 2, ground.z));
}

std::optional<Position> Teleporter::standPosition(const BlockPos &block) const {
    NavigationWorld terrain(blocks_);
    if (!terrain.known(block) || terrain.dangerous(block)) {
        return std::nullopt;
    }
    const auto levels = terrain.surfaces(block.x, block.z, float(block.y), float(block.y) + 1.5f);
    for (auto i = levels.rbegin(); i != levels.rend(); ++i) {
        const MotionVector feet{block.x + 0.5f, *i, block.z + 0.5f};
        if (terrain.clear(feet, false) && terrain.supported(feet)) {
            return Position{feet.x, feet.y + kPlayerEyeHeight, feet.z};
        }
    }
    return std::nullopt;
}

std::optional<Position> Teleporter::safePositionAbove(const BlockPos &block) const {
    const auto range = blocks_.heightRange(blocks_.dimension());
    for (int y = std::max(block.y, range.minimumY()); y <= range.maximumY() - 2; ++y) {
        const BlockPos ground{block.x, y, block.z};
        if (auto position = standPosition(ground)) {
            return position;
        }
    }
    return std::nullopt;
}

std::optional<BlockPos> Teleporter::teleportToNearestBlock(const std::function<bool(const std::string &)> &matches,
                                                           TeleportMode mode) {
    unreachable_ = false;
    const Position origin = position();
    const auto found = blocks_.findLoaded([&matches](const BlockState &state) {
        return matches(state.name);
    });
    std::vector<std::tuple<double, BlockPos, Position>> candidates;
    for (const auto &candidate : found) {
        if (const auto destination = standPosition(candidate)) {
            candidates.emplace_back(lengthSquared(subtract(*destination, origin)), candidate, *destination);
        }
    }
    if (candidates.empty()) {
        return std::nullopt;
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
        return std::get<0>(left) < std::get<0>(right);
    });
    if (mode == TeleportMode::SafeTween) {
        const size_t checks = std::min(candidates.size(), kReachabilityChecks);
        for (size_t index = 0; index < checks; ++index) {
            const auto &[squared, block, destination] = candidates[index];
            if (reachable(destination)) {
                if (!startTween(destination, true, true)) {
                    return std::nullopt;
                }
                return block;
            }
        }
        unreachable_ = true;
        return std::nullopt;
    }
    const auto &bestBlock = std::get<1>(candidates.front());
    const auto &bestDestination = std::get<2>(candidates.front());
    if (isTweenMode(mode)) {
        startTween(bestDestination, false);
        return bestBlock;
    }
    cancelTween();
    if (!teleport(bestDestination)) {
        return std::nullopt;
    }
    return bestBlock;
}

std::optional<Position> Teleporter::teleportToNearestSurface(TeleportMode mode) {
    unreachable_ = false;
    const Position origin = position();
    const int baseX = static_cast<int>(std::floor(origin.x));
    const int baseZ = static_cast<int>(std::floor(origin.z));
    const auto range = blocks_.heightRange(blocks_.dimension());
    double bestDistance = std::numeric_limits<double>::max();
    std::optional<Position> best;
    for (int x = baseX - kSurfaceRadius; x <= baseX + kSurfaceRadius; ++x) {
        for (int z = baseZ - kSurfaceRadius; z <= baseZ + kSurfaceRadius; ++z) {
            for (int y = range.maximumY(); y >= range.minimumY(); --y) {
                if (!isSolidGround(blockName(x, y, z))) {
                    continue;
                }
                const BlockPos ground{x, y, z};
                if (safeGround(ground)) {
                    const Position destination = aboveGround(ground);
                    const double distance = lengthSquared(subtract(destination, origin));
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        best = destination;
                    }
                }
                break;
            }
        }
    }
    if (!best) {
        return std::nullopt;
    }
    if (isTweenMode(mode)) {
        if (!teleportWithMode(*best, mode)) {
            return std::nullopt;
        }
        return best;
    }
    if (teleport(*best)) {
        return best;
    }
    return std::nullopt;
}

std::optional<std::pair<std::string, Position>> Teleporter::teleportToPlayer(const std::string &selection,
                                                                             TeleportMode mode) {
    unreachable_ = false;
    const auto wanted = lower(trimmed(selection));
    const bool nearest = wanted.empty() || wanted == "nearest";
    const Position origin = position();
    double bestDistance = std::numeric_limits<double>::max();
    const Entity *best = nullptr;
    for (const auto &[runtimeId, entity] : world_.entities()) {
        if (!entity.isPlayer() || runtimeId == world_.player().runtimeId) {
            continue;
        }
        if (!nearest && lower(entity.name) != wanted) {
            continue;
        }
        const double distance = lengthSquared(subtract(fromVector(entity.position), origin));
        if (distance < bestDistance) {
            bestDistance = distance;
            best = &entity;
        }
    }
    if (best == nullptr) {
        return std::nullopt;
    }
    const Position destination = fromVector(best->position);
    const std::string name = best->name;
    if (!teleportWithMode(destination, mode)) {
        return std::nullopt;
    }
    return std::make_pair(name, destination);
}

std::vector<std::string> Teleporter::trackedPlayerNames() const {
    std::vector<std::string> names;
    for (const auto &[runtimeId, entity] : world_.entities()) {
        if (entity.isPlayer() && runtimeId != world_.player().runtimeId && !trimmed(entity.name).empty()) {
            names.push_back(entity.name);
        }
    }
    std::sort(names.begin(), names.end(), [](const std::string &left, const std::string &right) {
        return lower(left) < lower(right);
    });
    return names;
}

}
