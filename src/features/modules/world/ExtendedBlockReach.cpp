#include "solar/game/render/Shape.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <chrono>
#include <cmath>
#include <optional>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kRayStep = 0.05;
constexpr double kClientReach = 5.0;
constexpr std::chrono::milliseconds kDebounce{150};
constexpr float kMarkerDistance = 64.0f;
const uint32_t kMarkerColor = argb(0, 0, 0);

BlockPos blockAt(const CombatVec &point) {
    return {static_cast<int>(std::floor(point.x)), static_cast<int>(std::floor(point.y)),
            static_cast<int>(std::floor(point.z))};
}

class ExtendedBlockReach final : public Module {
public:
    ExtendedBlockReach()
        : Module({"extended_block_reach", "ExtendedBlockReach", ModuleCategory::World,
                  "Breaks and places blocks further than you normally reach.", false, {"blockreach", "ebr"}}),
          range_(decimal("range", "Range (blocks)", 10.0, 6.0, 30.0, 0.5)),
          breaking_(toggle("break", "Break", true)),
          placing_(toggle("place", "Place", true)) {
        setArrayInfo({"range"});
        range_.setHint("How far you reach; the server may refuse what is too far");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (breaking_.value() && packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::MissedSwing))) {
                breakAimed(event.context());
            }
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (placing_.value() && packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir)) {
                placeAimed(event.context(), packet.mItemInHand);
            }
        });
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto aim = aimed(context);
        if (!aim) return;
        auto &marker = canvas.box("marker", {aim->block.x + 0.5f, aim->block.y + 0.5f, aim->block.z + 0.5f},
                                  {1.0f, 1.0f, 1.0f}, kMarkerColor);
        marker.maxRenderDistance = kMarkerDistance;
    }

private:
    struct Aim {
        BlockPos block;
        BlockPos front;
    };

    std::optional<Aim> aimed(ModuleContext &context) const {
        const auto &player = context.world().player();
        const CombatVec eye = toCombatVec(player.position);
        const CombatVec direction = lookDirection(player.yaw, player.pitch);
        const auto &blocks = context.blocks();
        BlockPos front = blockAt(eye);
        for (double travelled = kRayStep; travelled <= range_.value(); travelled += kRayStep) {
            const auto cell = blockAt(eye + direction * travelled);
            if (replaceableBlock(blocks, cell)) {
                front = cell;
                continue;
            }
            if (travelled <= kClientReach) return std::nullopt;
            return Aim{cell, front};
        }
        return std::nullopt;
    }

    bool debounced(const BlockPos &block) {
        const auto now = Clock::now();
        if (last_ && *last_ == block && now - lastAt_ < kDebounce) return true;
        last_ = block;
        lastAt_ = now;
        return false;
    }

    void breakAimed(ModuleContext &context) {
        const auto aim = aimed(context);
        if (!aim || debounced(aim->block) || context.interactor().busy()) return;
        context.interactor().breakBlock(aim->block);
    }

    void placeAimed(ModuleContext &context, const ItemStack &held) {
        if (!usableBlockItem(held)) return;
        const auto aim = aimed(context);
        if (!aim || debounced(aim->front) || context.interactor().busy()) return;
        if (blockOccupied(context, aim->front.x, aim->front.y, aim->front.z)) return;
        context.interactor().place(aim->front, itemIdentifier(held));
    }

    DecimalSetting &range_;
    ToggleSetting &breaking_;
    ToggleSetting &placing_;
    std::optional<BlockPos> last_;
    Clock::time_point lastAt_{};
};

SOLAR_MODULE(ExtendedBlockReach);

}
}
