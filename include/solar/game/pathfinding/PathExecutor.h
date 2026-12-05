#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/game/pathfinding/NavigationTypes.h"

#include <memory>

class PlayerAuthInputPacket;

namespace solar {
class World;
class BlockWorld;

class PathExecutor {
public:
    PathExecutor(ModuleContext &context, World &world, const BlockWorld &blocks, int64_t &wireTick,
                 int64_t &clientTick);
    ~PathExecutor();
    bool start(const Position &eyeDestination, const PathOptions &options);
    void cancel(const std::string &reason = {});
    void reset();
    void update();
    void observe(const Packet &packet);
    bool drive(PlayerAuthInputPacket &input);
    bool active() const;
    PathExecutionStatus status() const;
    std::string detail() const;
    std::vector<Position> points() const;
    std::optional<BlockPos> breakTarget() const;
    bool breaking() const;
    static bool observes(MinecraftPacketIds id);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
