#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/game/pathfinding/NavigationTypes.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/PlayerBlockActionData.h"

#include <functional>
#include <optional>

namespace solar {

struct BlockLookup;
struct BlockState;
class BlockWorld;

enum class BlockUseKind : int32_t {
    ClickBlock = 0,
    ClickAir = 1,
    Destroy = 2
};

enum class BreakStep {
    Mining,
    Destroyed,
    Changed
};

class BreakProgress {
public:
    BreakStep advance(PlayerAuthInputPacket &packet, const BlockAim &aim, uint32_t networkId, float rate,
                      bool serverAuthoritative);
    void abort(ModuleContext &context, uint64_t runtimeId);
    void reset();
    const std::optional<BlockAim> &target() const;

private:
    std::optional<BlockAim> target_;
    uint32_t networkId_ = 0;
    float progress_ = 0.0f;
};

struct BlockSupport {
    BlockPos position;
    int face = 0;
    Vector3f clicked;
    const BlockState *state = nullptr;
    uint32_t networkId = 0;

    BlockAim aim() const;
    Vector3f point() const;
};

inline constexpr int kBlockFaceDown = 0;
inline constexpr int kBlockFaceUp = 1;

int oppositeFace(int face);
BlockPos faceOffset(const BlockPos &position, int face);
bool replaceableBlock(const BlockWorld &blocks, const BlockPos &position);
std::optional<BlockSupport> findSupport(const BlockWorld &blocks, const BlockPos &target,
                                        const std::function<bool(const BlockSupport &)> &accept = {});
InventoryTransactionPacket placeTransaction(const BlockSupport &support, int hotbarSlot, const ItemStack &held,
                                            const Vector3f &playerPosition);

bool placeAgainstSupport(ModuleContext &context, const BlockPos &target, int hotbarSlot, const ItemStack &held);
bool usableBlockItem(const ItemStack &item);

void addInputFlag(PlayerAuthInputPacket &packet, PlayerAuthInputData flag);
void removeInputFlag(PlayerAuthInputPacket &packet, PlayerAuthInputData flag);
void addBlockAction(PlayerAuthInputPacket &packet, PlayerActionType type, const BlockAim &aim);
void writeBlockUse(PlayerAuthInputPacket &packet, BlockUseKind kind, const BlockAim &aim, int hotbarSlot,
                   const ItemStack &held, const BlockLookup &clicked);
InventoryTransactionPacket clickBlockTransaction(const BlockAim &aim, int hotbarSlot, const ItemStack &held,
                                                 const Vector3f &playerPosition);
InventoryTransactionPacket clickAirTransaction(int hotbarSlot, const ItemStack &held, const Vector3f &playerPosition);
InventoryTransactionPacket attackTransaction(uint64_t runtimeId, int hotbarSlot, const ItemStack &held,
                                             const Vector3f &playerPosition,
                                             const Vector3f &clickPosition = {0.0f, 0.9f, 0.0f});
InventoryTransactionPacket releaseItemTransaction(int hotbarSlot, const ItemStack &held, const Vector3f &headPosition);
void faceTowards(PlayerAuthInputPacket &packet, const MotionVector &eye, const MotionVector &point);

}
