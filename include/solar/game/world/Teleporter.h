#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/game/pathfinding/Pathfinder.h"
#include "solar/game/world/BlockWorld.h"

#include "Core/Math/Vector3f.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class PlayerAuthInputPacket;

namespace solar {

class World;
class PathExecutor;

enum class TeleportMode {
    Normal,
    Tween,
    SafeTween
};

const std::vector<std::string> &teleportModeNames();
std::optional<TeleportMode> parseTeleportMode(const std::string &text);
bool isTweenMode(TeleportMode mode);

class Teleporter {
public:
    static constexpr double kDefaultTweenStep = 2.0;
    static constexpr double kDefaultTweenDelay = 0.05;

    Teleporter(ModuleContext &context, World &world, const BlockWorld &blocks);
    ~Teleporter();

    Teleporter(const Teleporter &) = delete;
    Teleporter &operator=(const Teleporter &) = delete;

    static bool observes(PacketDirection direction, MinecraftPacketIds id);
    void observe(PacketDirection direction, const Packet &packet);
    void update();
    bool interceptClient(Packet &packet, bool &rewritten);
    bool rewriteServer(Packet &packet) const;
    PathOptions &pathOptions();
    bool startPath(const Position &eyeDestination, const PathOptions &options);
    void stopPath();
    bool pathActive() const;
    bool pathBreaking() const;
    uint64_t pathGeneration() const;
    PathExecutionStatus pathStatus() const;
    std::string pathDetail() const;
    std::vector<Position> pathPoints() const;
    std::optional<BlockPos> pathBreakTarget() const;
    bool pathManualInput() const;
    void setPathPauseOnManualInput(bool pause);

    double tweenStep() const;
    double tweenDelay() const;
    void setTween(double step, double delay);
    bool tweening() const;
    void cancelTween();

    bool teleport(const Position &destination);
    bool teleportWithMode(const Position &destination, TeleportMode mode);
    bool reachable(const Position &destination) const;
    bool lastTargetUnreachable() const;
    std::chrono::steady_clock::time_point lastFlight() const { return lastFlight_; }

    std::optional<Position> standPosition(const BlockPos &block) const;
    std::optional<Position> safePositionAbove(const BlockPos &block) const;
    std::optional<BlockPos> teleportToNearestBlock(const std::function<bool(const std::string &)> &matches,
                                                   TeleportMode mode);
    std::optional<Position> teleportToNearestSurface(TeleportMode mode);
    std::optional<std::pair<std::string, Position>> teleportToPlayer(const std::string &selection, TeleportMode mode);
    std::vector<std::string> trackedPlayerNames() const;
    void moveClient(const Position &destination, float yaw, float pitch, float headYaw);
    std::unique_ptr<PlayerAuthInputPacket> syntheticInput(const Position &position) const;

private:
    struct Tween;

    Position position() const;
    bool stepFlight(const Position &destination);
    void placeClient(const Position &destination);
    bool startTween(const Position &destination, bool safe, bool checked = false);
    void advanceTween();

    std::optional<std::string> blockName(int x, int y, int z) const;
    bool safeGround(const BlockPos &ground) const;
    ModuleContext &context_;
    World &world_;
    const BlockWorld &blocks_;
    std::unique_ptr<PlayerAuthInputPacket> lastInput_;
    std::unique_ptr<Tween> tween_;
    int64_t wireTick_ = 0;
    int64_t clientTick_ = 0;
    bool tickRebased_ = false;
    bool unreachable_ = false;
    bool pathManualInput_ = false;
    bool pathPauseOnManualInput_ = false;
    bool pathOwned_ = false;
    std::string pathController_ = "pathfind";
    uint64_t pathGeneration_ = 0;
    PathOptions pathOptions_;
    std::unique_ptr<PathExecutor> executor_;
    double tweenStep_ = kDefaultTweenStep;
    double tweenDelay_ = kDefaultTweenDelay;
    std::chrono::steady_clock::time_point lastFlight_{};
};

}
