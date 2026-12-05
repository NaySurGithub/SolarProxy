#include "solar/game/world/BlockInteractor.h"

#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <cmath>
#include <utility>

namespace solar {
namespace {

constexpr float kReach = 6.0f;
constexpr int kConfirmTicks = 60;
constexpr int kMaximumTicks = 1200;
constexpr float kEntityCenter = 0.9f;

MotionVector motionVector(const Vector3f &value) {
    return {value.x, value.y, value.z};
}

}

BlockInteractor::BlockInteractor(ModuleContext &context, const World &world, const BlockWorld &blocks)
    : context_(context), world_(world), blocks_(blocks), terrain_(blocks) {
}

void BlockInteractor::place(const BlockPos &target, const std::string &item, InteractionCallback done) {
    Task task;
    task.kind = Kind::Place;
    task.block = target;
    task.item = item;
    task.done = std::move(done);
    enqueue(std::move(task));
}

void BlockInteractor::breakBlock(const BlockPos &target, InteractionCallback done) {
    Task task;
    task.kind = Kind::Break;
    task.block = target;
    task.done = std::move(done);
    enqueue(std::move(task));
}

uint64_t BlockInteractor::breakBlockOwned(const BlockPos &target, InteractionCallback done, MiningToolPolicy policy) {
    Task task;
    task.kind = Kind::Break;
    task.block = target;
    task.done = std::move(done);
    task.ownerId = nextOwnerId_++;
    task.toolPolicy = policy;
    if (!nextOwnerId_) {
        ++nextOwnerId_;
    }
    const uint64_t id = task.ownerId;
    enqueue(std::move(task));
    return id;
}

bool BlockInteractor::cancelOwned(uint64_t taskId) {
    if (!taskId) {
        return false;
    }
    for (auto it = tasks_.begin(); it != tasks_.end(); ++it) {
        if (it->ownerId != taskId) {
            continue;
        }
        if (it == tasks_.begin()) {
            breaking_.abort(context_, world_.player().runtimeId);
            breaking_.reset();
        }
        auto done = std::move(it->done);
        tasks_.erase(it);
        if (done) {
            done(InteractionResult::Cancelled);
        }
        return true;
    }
    return false;
}

bool BlockInteractor::busyExceptOwned(uint64_t taskId) const {
    for (const auto &task : tasks_) {
        if (!taskId || task.ownerId != taskId) {
            return true;
        }
    }
    return false;
}

void BlockInteractor::useOn(const BlockPos &target, InteractionCallback done) {
    Task task;
    task.kind = Kind::UseOn;
    task.block = target;
    task.done = std::move(done);
    enqueue(std::move(task));
}

void BlockInteractor::useItem(InteractionCallback done) {
    Task task;
    task.kind = Kind::UseItem;
    task.done = std::move(done);
    enqueue(std::move(task));
}

void BlockInteractor::attack(uint64_t runtimeId, InteractionCallback done) {
    Task task;
    task.kind = Kind::Attack;
    task.entity = runtimeId;
    task.done = std::move(done);
    enqueue(std::move(task));
}

bool BlockInteractor::busy() const {
    return !tasks_.empty();
}

void BlockInteractor::cancel() {
    breaking_.abort(context_, world_.player().runtimeId);
    while (!tasks_.empty()) {
        finish(InteractionResult::Cancelled);
    }
}

void BlockInteractor::reset() {
    breaking_.reset();
    while (!tasks_.empty()) {
        finish(InteractionResult::Cancelled);
    }
}

void BlockInteractor::enqueue(Task task) {
    tasks_.push_back(std::move(task));
}

void BlockInteractor::finish(InteractionResult result) {
    auto task = std::move(tasks_.front());
    tasks_.pop_front();
    breaking_.reset();
    if (task.done) {
        task.done(result);
    }
}

bool BlockInteractor::drive(PlayerAuthInputPacket &input) {
    if (tasks_.empty() || !world_.player().initialized) {
        return false;
    }
    auto &task = tasks_.front();
    if (++task.ticks > kMaximumTicks) {
        breaking_.abort(context_, world_.player().runtimeId);
        finish(InteractionResult::TimedOut);
        return false;
    }
    const auto eye = motionVector(input.mPosition);
    switch (task.kind) {
    case Kind::Place:
        return stepPlace(task, input, eye);
    case Kind::Break:
        return stepBreak(task, input, eye);
    case Kind::UseOn:
        return stepUseOn(task, input, eye);
    case Kind::UseItem:
        return stepUseItem(input);
    case Kind::Attack:
        return stepAttack(task, input, eye);
    }
    return false;
}

bool BlockInteractor::ready(int slot) {
    auto &inventory = context_.inventory();
    if (inventory.pending()) {
        return false;
    }
    if (slot >= Inventory::kHotbarSize) {
        inventory.swap({ContainerKind::Inventory, slot}, {ContainerKind::Inventory, inventory.selectedSlot()});
        return false;
    }
    if (inventory.selectedSlot() != slot) {
        inventory.select(slot);
    }
    return inventory.selectedSlot() == slot;
}

bool BlockInteractor::confirmed(Task &task, bool done) {
    if (done) {
        finish(InteractionResult::Done);
    } else if (++task.waitTicks > kConfirmTicks) {
        finish(InteractionResult::Rejected);
    }
    return false;
}

bool BlockInteractor::stepPlace(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye) {
    const auto current = blocks_.blockAt(task.block.x, task.block.y, task.block.z);
    if (task.sent) {
        return confirmed(task, current.found() && !terrain_.air(task.block));
    }
    if (!current.found()) {
        finish(InteractionResult::Missing);
        return false;
    }
    if (!terrain_.air(task.block)) {
        finish(InteractionResult::Rejected);
        return false;
    }
    const auto slot = context_.inventory().find(task.item);
    if (!slot) {
        finish(InteractionResult::Missing);
        return false;
    }
    if (!ready(slot->slot)) {
        return false;
    }
    const auto aim = terrain_.placement(eye, task.block);
    if (!aim || aim->distance > kReach) {
        finish(InteractionResult::Unreachable);
        return false;
    }
    faceTowards(input, eye, aim->lookPoint);
    const auto &inventory = context_.inventory();
    context_.sendToServer(clickBlockTransaction(*aim, inventory.selectedSlot(), inventory.heldItem(), input.mPosition));
    task.sent = true;
    return true;
}

bool BlockInteractor::stepBreak(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye) {
    if (task.sent) {
        return confirmed(task, terrain_.air(task.block));
    }
    const auto current = blocks_.blockAt(task.block.x, task.block.y, task.block.z);
    if (!current.found()) {
        finish(InteractionResult::Missing);
        return false;
    }
    if (terrain_.air(task.block)) {
        finish(InteractionResult::Done);
        return false;
    }
    const auto &player = world_.player();
    const auto feet = motionVector(player.feetPosition());
    const PathCost costs(blocks_, terrain_, context_.inventory(), player);
    if (!breaking_.target()) {
        const auto tool = costs.breaking(task.block, feet, player.onGround, task.toolPolicy);
        if (!tool) {
            finish(InteractionResult::Rejected);
            return false;
        }
        if (!ready(tool->slot)) {
            return false;
        }
    }
    auto aim = terrain_.aim(eye, task.block);
    if (aim && aim->distance < 1.0e-5f) {
        for (const auto &box : terrain_.boxes(task.block)) {
            if (eye.x > box.minX && eye.x < box.maxX && eye.y > box.minY && eye.y < box.maxY && eye.z > box.minZ &&
                eye.z < box.maxZ) {
                aim->face = kBlockFaceUp;
                aim->point = {eye.x, box.maxY, eye.z};
                aim->lookPoint = aim->point;
                aim->distance = box.maxY - eye.y;
                break;
            }
        }
    }
    if (!aim || aim->distance > kReach) {
        breaking_.abort(context_, player.runtimeId);
        finish(InteractionResult::Unreachable);
        return false;
    }
    const auto &inventory = context_.inventory();
    if (task.toolPolicy != MiningToolPolicy::Any &&
        (!canHarvestBlock(current.state->name, itemIdentifier(inventory.heldItem())) ||
         (task.toolPolicy == MiningToolPolicy::HarvestWithoutSilkTouch &&
          enchantmentLevel(inventory.heldItem(), 16) > 0))) {
        breaking_.abort(context_, player.runtimeId);
        breaking_.reset();
        return false;
    }
    const float rate = player.gameMode == 1
                           ? 1.0f
                           : destroyProgressPerTick(current.state->name,
                                                    costs.conditions(inventory.heldItem(), feet, player.onGround));
    if (!std::isfinite(rate) || rate <= 0.0f) {
        breaking_.abort(context_, player.runtimeId);
        finish(InteractionResult::Rejected);
        return false;
    }
    faceTowards(input, eye, aim->lookPoint);
    const auto step = breaking_.advance(input, *aim, current.networkId, rate, player.serverBlockBreaking);
    if (step == BreakStep::Changed) {
        breaking_.reset();
        return false;
    }
    if (step == BreakStep::Destroyed) {
        if (!player.serverBlockBreaking) {
            writeBlockUse(input, BlockUseKind::Destroy, *aim, inventory.selectedSlot(), inventory.heldItem(), current);
        }
        task.sent = true;
    }
    return true;
}

bool BlockInteractor::stepUseOn(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye) {
    const auto aim = terrain_.aim(eye, task.block);
    if (!aim || aim->distance > kReach) {
        finish(InteractionResult::Unreachable);
        return false;
    }
    faceTowards(input, eye, aim->lookPoint);
    const auto &inventory = context_.inventory();
    context_.sendToServer(clickBlockTransaction(*aim, inventory.selectedSlot(), inventory.heldItem(), input.mPosition));
    finish(InteractionResult::Done);
    return true;
}

bool BlockInteractor::stepUseItem(PlayerAuthInputPacket &input) {
    const auto &inventory = context_.inventory();
    context_.sendToServer(clickAirTransaction(inventory.selectedSlot(), inventory.heldItem(), input.mPosition));
    finish(InteractionResult::Done);
    return false;
}

bool BlockInteractor::stepAttack(Task &task, PlayerAuthInputPacket &input, const MotionVector &eye) {
    const auto *entity = world_.entity(task.entity);
    if (entity == nullptr) {
        finish(InteractionResult::Missing);
        return false;
    }
    const auto feet = entity->feetPosition();
    const MotionVector center{feet.x, feet.y + kEntityCenter, feet.z};
    if (std::sqrt((center - eye).horizontalLengthSquared()) > kReach) {
        finish(InteractionResult::Unreachable);
        return false;
    }
    faceTowards(input, eye, center);
    const auto &inventory = context_.inventory();
    context_.sendToServer(
        attackTransaction(task.entity, inventory.selectedSlot(), inventory.heldItem(), input.mPosition));
    finish(InteractionResult::Done);
    return true;
}

}
