#include "solar/game/world/BlockActions.h"

#include "solar/game/pathfinding/MotionMath.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Types/BlockDefinition.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace solar {
namespace {

constexpr int kFaceOffsets[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};

}

BlockAim BlockSupport::aim() const {
    BlockAim value;
    value.block = position;
    value.face = face;
    value.point = {position.x + clicked.x, position.y + clicked.y, position.z + clicked.z};
    return value;
}

Vector3f BlockSupport::point() const {
    return {position.x + clicked.x, position.y + clicked.y, position.z + clicked.z};
}

int oppositeFace(int face) {
    return face % 2 == 0 ? face + 1 : face - 1;
}

BlockPos faceOffset(const BlockPos &position, int face) {
    return {position.x + kFaceOffsets[face][0], position.y + kFaceOffsets[face][1], position.z + kFaceOffsets[face][2]};
}

bool replaceableBlock(const BlockWorld &blocks, const BlockPos &position) {
    const auto lookup = blocks.blockAt(position.x, position.y, position.z);
    if (!lookup.found()) {
        return false;
    }
    const auto &name = lookup.state->name;
    return name == "minecraft:air" || name == "minecraft:water" || name == "minecraft:flowing_water" ||
           name == "minecraft:lava" || name == "minecraft:flowing_lava";
}

std::optional<BlockSupport> findSupport(const BlockWorld &blocks, const BlockPos &target,
                                        const std::function<bool(const BlockSupport &)> &accept) {
    for (int face = 0; face < 6; ++face) {
        const auto position = faceOffset(target, face);
        if (replaceableBlock(blocks, position)) {
            continue;
        }
        const auto lookup = blocks.blockAt(position.x, position.y, position.z);
        if (!lookup.found()) {
            continue;
        }
        const int clickedFace = oppositeFace(face);
        const auto *direction = kFaceOffsets[clickedFace];
        BlockSupport support;
        support.position = position;
        support.face = clickedFace;
        support.clicked = {0.5f + direction[0] * 0.5f, 0.5f + direction[1] * 0.5f, 0.5f + direction[2] * 0.5f};
        support.state = lookup.state;
        support.networkId = lookup.networkId;
        if (!accept || accept(support)) {
            return support;
        }
    }
    return std::nullopt;
}

InventoryTransactionPacket placeTransaction(const BlockSupport &support, int hotbarSlot, const ItemStack &held,
                                            const Vector3f &playerPosition) {
    auto packet = clickBlockTransaction(support.aim(), hotbarSlot, held, playerPosition);
    if (support.state != nullptr) {
        packet.mBlockDefinition = std::make_shared<BlockDefinition>(
            support.state->name, static_cast<int>(support.networkId), support.state->states);
    }
    packet.mClientInteractPrediction = ItemUsePredictedResult::Success;
    return packet;
}

bool placeAgainstSupport(ModuleContext &context, const BlockPos &target, int hotbarSlot, const ItemStack &held) {
    if (!replaceableBlock(context.blocks(), target)) {
        return false;
    }
    const auto support = findSupport(context.blocks(), target);
    if (!support) {
        return false;
    }
    context.sendToServer(placeTransaction(*support, hotbarSlot, held, context.world().player().position));
    return true;
}

bool usableBlockItem(const ItemStack &item) {
    return !item.isAir() && item.mCount > 0 && item.mBlockDefinition != nullptr;
}

void addInputFlag(PlayerAuthInputPacket &packet, PlayerAuthInputData flag) {
    const auto value = static_cast<int32_t>(flag);
    if (std::find(packet.mInputData.begin(), packet.mInputData.end(), value) == packet.mInputData.end()) {
        packet.mInputData.push_back(value);
    }
}

void removeInputFlag(PlayerAuthInputPacket &packet, PlayerAuthInputData flag) {
    const auto value = static_cast<int32_t>(flag);
    packet.mInputData.erase(std::remove(packet.mInputData.begin(), packet.mInputData.end(), value),
                            packet.mInputData.end());
}

void addBlockAction(PlayerAuthInputPacket &packet, PlayerActionType type, const BlockAim &aim) {
    PlayerBlockActionData value;
    value.mAction = type;
    value.mBlockPosition = {aim.block.x, aim.block.y, aim.block.z};
    value.mFace = aim.face;
    packet.mPlayerActions.push_back(value);
    addInputFlag(packet, PlayerAuthInputData::PerformBlockActions);
}

void writeBlockUse(PlayerAuthInputPacket &packet, BlockUseKind kind, const BlockAim &aim, int hotbarSlot,
                   const ItemStack &held, const BlockLookup &clicked) {
    auto &use = packet.mItemUseTransaction;
    use = ItemUseTransaction{};
    use.mActionType = static_cast<int32_t>(kind);
    use.mBlockPosition = {aim.block.x, aim.block.y, aim.block.z};
    use.mBlockFace = aim.face;
    use.mHotbarSlot = hotbarSlot;
    use.mItemInHand = held;
    use.mPlayerPosition = packet.mPosition;
    use.mClickPosition = {std::clamp(aim.point.x - aim.block.x, 0.0f, 1.0f),
                          std::clamp(aim.point.y - aim.block.y, 0.0f, 1.0f),
                          std::clamp(aim.point.z - aim.block.z, 0.0f, 1.0f)};
    if (clicked.found()) {
        use.mBlockDefinition = std::make_shared<BlockDefinition>(clicked.state->name,
                                                                 static_cast<int>(clicked.networkId),
                                                                 clicked.state->states);
    }
    use.mTriggerType = ItemUseTriggerType::PlayerInput;
    use.mClientInteractPrediction = ItemUsePredictedResult::Success;
    packet.mHasItemUseTransaction = true;
    addInputFlag(packet, PlayerAuthInputData::PerformItemInteraction);
}

InventoryTransactionPacket clickBlockTransaction(const BlockAim &aim, int hotbarSlot, const ItemStack &held,
                                                 const Vector3f &playerPosition) {
    InventoryTransactionPacket packet;
    packet.mTransactionType = InventoryTransactionType::ItemUse;
    packet.mActionType = static_cast<int32_t>(BlockUseKind::ClickBlock);
    packet.mTriggerType = ItemUseTriggerType::PlayerInput;
    packet.mBlockPosition = {aim.block.x, aim.block.y, aim.block.z};
    packet.mBlockFace = aim.face;
    packet.mHotbarSlot = hotbarSlot;
    packet.mItemInHand = held;
    packet.mPlayerPosition = playerPosition;
    packet.mClickPosition = {std::clamp(aim.point.x - aim.block.x, 0.0f, 1.0f),
                             std::clamp(aim.point.y - aim.block.y, 0.0f, 1.0f),
                             std::clamp(aim.point.z - aim.block.z, 0.0f, 1.0f)};
    return packet;
}

InventoryTransactionPacket clickAirTransaction(int hotbarSlot, const ItemStack &held, const Vector3f &playerPosition) {
    InventoryTransactionPacket packet;
    packet.mTransactionType = InventoryTransactionType::ItemUse;
    packet.mActionType = static_cast<int32_t>(BlockUseKind::ClickAir);
    packet.mBlockPosition = {0, 0, 0};
    packet.mBlockFace = 0;
    packet.mHotbarSlot = hotbarSlot;
    packet.mItemInHand = held;
    packet.mPlayerPosition = playerPosition;
    return packet;
}

InventoryTransactionPacket attackTransaction(uint64_t runtimeId, int hotbarSlot, const ItemStack &held,
                                             const Vector3f &playerPosition, const Vector3f &clickPosition) {
    InventoryTransactionPacket packet;
    packet.mTransactionType = InventoryTransactionType::ItemUseOnEntity;
    packet.mRuntimeActorId = static_cast<int64_t>(runtimeId);
    packet.mActionType = 1;
    packet.mHotbarSlot = hotbarSlot;
    packet.mItemInHand = held;
    packet.mPlayerPosition = playerPosition;
    packet.mClickPosition = clickPosition;
    return packet;
}

InventoryTransactionPacket releaseItemTransaction(int hotbarSlot, const ItemStack &held, const Vector3f &headPosition) {
    InventoryTransactionPacket packet;
    packet.mTransactionType = InventoryTransactionType::ItemRelease;
    packet.mActionType = 0;
    packet.mHotbarSlot = hotbarSlot;
    packet.mItemInHand = held;
    packet.mHeadPosition = headPosition;
    return packet;
}

BreakStep BreakProgress::advance(PlayerAuthInputPacket &packet, const BlockAim &aim, uint32_t networkId, float rate,
                                 bool serverAuthoritative) {
    bool destroy = false;
    bool continued = false;
    if (!target_) {
        target_ = aim;
        networkId_ = networkId;
        progress_ = 0.0f;
        addBlockAction(packet, PlayerActionType::StartBreak, aim);
        destroy = rate >= 1.0f;
    } else {
        if (networkId != networkId_) {
            return BreakStep::Changed;
        }
        progress_ += rate;
        destroy = progress_ >= 1.0f;
        continued = true;
    }
    if (!destroy) {
        if (!serverAuthoritative) {
            addBlockAction(packet, PlayerActionType::ContinueBreak, aim);
        }
        return BreakStep::Mining;
    }
    if (serverAuthoritative) {
        if (continued) {
            addBlockAction(packet, PlayerActionType::BlockContinueDestroy, aim);
        }
        addBlockAction(packet, PlayerActionType::BlockPredictDestroy, aim);
    } else {
        addBlockAction(packet, PlayerActionType::StopBreak, BlockAim{});
    }
    return BreakStep::Destroyed;
}

void BreakProgress::abort(ModuleContext &context, uint64_t runtimeId) {
    if (target_) {
        PlayerActionPacket packet;
        packet.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        packet.mAction = PlayerActionType::AbortBreak;
        packet.mBlockPosition = {target_->block.x, target_->block.y, target_->block.z};
        packet.mFace = target_->face;
        context.sendToServer(packet);
    }
    reset();
}

void BreakProgress::reset() {
    target_.reset();
    networkId_ = 0;
    progress_ = 0.0f;
}

const std::optional<BlockAim> &BreakProgress::target() const {
    return target_;
}

void faceTowards(PlayerAuthInputPacket &packet, const MotionVector &eye, const MotionVector &point) {
    const auto delta = point - eye;
    const float yaw = std::atan2(-delta.x, delta.z) * 180.0f / motion::Pi;
    const float pitch = -std::atan2(delta.y, std::sqrt(delta.horizontalLengthSquared())) * 180.0f / motion::Pi;
    packet.mRotation = {pitch, yaw, yaw};
    packet.mInteractRotationX = pitch;
    packet.mInteractRotationY = yaw;
}

}
