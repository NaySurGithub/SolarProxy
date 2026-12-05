#pragma once

#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Coordinates.h"
#include "solar/interface/module/ModuleContext.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <string>

class PlayerAuthInputPacket;

namespace solar {

class BlockWorld;
class World;

enum class InteractionResult { Done, Rejected, Unreachable, Missing, TimedOut, Cancelled };

using InteractionCallback = std::function<void(InteractionResult)>;

class BlockInteractor {
public:
    BlockInteractor(ModuleContext &context, const World &world, const BlockWorld &blocks);

    void place(const BlockPos &target, const std::string &item, InteractionCallback done = {});
    void breakBlock(const BlockPos &target, InteractionCallback done = {});
    uint64_t breakBlockOwned(const BlockPos &target, InteractionCallback done = {},
                             MiningToolPolicy policy = MiningToolPolicy::Any);
    bool cancelOwned(uint64_t taskId);
    bool busyExceptOwned(uint64_t taskId) const;
    void useOn(const BlockPos &target, InteractionCallback done = {});
    void useItem(InteractionCallback done = {});
    void attack(uint64_t runtimeId, InteractionCallback done = {});

    bool busy() const;
    void cancel();
    void reset();
    bool drive(PlayerAuthInputPacket &input);

private:
    enum class Kind { Place, Break, UseOn, UseItem, Attack };

    struct Task {
        Kind kind = Kind::UseItem;
        BlockPos block;
        std::string item;
        uint64_t entity = 0;
        InteractionCallback done;
        uint64_t ownerId = 0;
        MiningToolPolicy toolPolicy = MiningToolPolicy::Any;
        int ticks = 0;
        int waitTicks = 0;
        bool sent = false;
    };

    void enqueue(Task task);
    void finish(InteractionResult result);
    bool ready(int slot);
    bool stepPlace(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye);
    bool stepBreak(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye);
    bool stepUseOn(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye);
    bool stepUseItem(PlayerAuthInputPacket &input);
    bool stepAttack(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye);
    bool confirmed(Task &task, bool done);

    ModuleContext &context_;
    const World &world_;
    const BlockWorld &blocks_;
    NavigationWorld terrain_;
    BreakProgress breaking_;
    std::deque<Task> tasks_;
    uint64_t nextOwnerId_ = 1;
};

}
