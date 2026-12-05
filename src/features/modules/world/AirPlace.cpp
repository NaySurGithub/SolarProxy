#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kRayStep = 0.05;
constexpr double kMinimumRange = 1.0;
constexpr double kMaximumRange = 6.0;
constexpr std::chrono::milliseconds kDebounce{150};
constexpr float kMarkerDistance = 64.0f;
const uint32_t kMarkerColor = argb(0, 0, 0);

BlockPos blockAt(const CombatVec &point) {
    return {static_cast<int>(std::floor(point.x)), static_cast<int>(std::floor(point.y)),
            static_cast<int>(std::floor(point.z))};
}

class AirPlace final : public Module {
public:
    AirPlace()
        : Module({"air_place", "AirPlace", ModuleCategory::World,
                  "Places the held block in the air where you aim, with no block to click against.", false, {"ap"}}),
          range_(decimal("range", "Range (blocks)", 5.0, kMinimumRange, kMaximumRange, 0.5)) {
        setUsages({"<range>"});
        setForm(chat::gray() +
                    "Right click in the air with a block to place it where you aim, at the chosen distance.\n" +
                    chat::gray() + "A black box shows the block that will be filled.\n" + chat::gray() +
                    "Shortcuts: " + chat::code('6') + ".airplace on" + chat::gray() + ", " + chat::code('6') +
                    ".airplace off" + chat::gray() + ", " + chat::code('6') + ".airplace 5",
                false);
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir)) {
                use(event.context(), packet.mHotbarSlot, packet.mItemInHand);
            }
        });
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        if (!usableBlockItem(context.inventory().heldItem())) {
            return;
        }
        const auto target = aimedTarget(context);
        if (!target) {
            return;
        }
        auto &marker = canvas.box("marker", {target->x + 0.5f, target->y + 0.5f, target->z + 0.5f},
                                  {1.0f, 1.0f, 1.0f}, kMarkerColor);
        marker.maxRenderDistance = kMarkerDistance;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        double range = 0.0;
        try {
            size_t used = 0;
            range = std::stod(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        range = std::clamp(range, kMinimumRange, kMaximumRange);
        std::ostringstream text;
        text << range;
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, range_, text.str());
        }
        context.message(chat::code('6') + trf(context, "{0} Range has been set to {1}!", {"AirPlace", chat::code('f') + text.str() + chat::code('6')}));
        return true;
    }

private:
    std::optional<BlockPos> aimedTarget(ModuleContext &context) const {
        const auto &player = context.world().player();
        const CombatVec eye = toCombatVec(player.position);
        const CombatVec direction = lookDirection(player.yaw, player.pitch);
        const double distance = std::clamp(range_.value(), kMinimumRange, kMaximumRange);
        const auto &blocks = context.blocks();
        for (double travelled = kRayStep; travelled < distance; travelled += kRayStep) {
            if (!replaceableBlock(blocks, blockAt(eye + direction * travelled))) {
                return std::nullopt;
            }
        }
        const auto target = blockAt(eye + direction * distance);
        if (!replaceableBlock(blocks, target) || blockOccupied(context, target.x, target.y, target.z)) {
            return std::nullopt;
        }
        return target;
    }

    void use(ModuleContext &context, int slot, const ItemStack &held) {
        if (!usableBlockItem(held)) {
            return;
        }
        const auto target = aimedTarget(context);
        if (!target) {
            return;
        }
        const auto now = Clock::now();
        if (lastTarget_ && *lastTarget_ == *target && now - lastAt_ < kDebounce) {
            return;
        }
        lastTarget_ = *target;
        lastAt_ = now;
        if (!placeAgainstSupport(context, *target, slot, held)) {
            placeInPlace(context, *target, slot, held);
        }
        context.flushServer();
        UpdateBlockPacket local;
        local.mBlockPosition = {target->x, target->y, target->z};
        local.mRuntimeId = static_cast<uint32_t>(held.mBlockDefinition->getRuntimeId());
        local.mFlags = 0;
        local.mDataLayer = 0;
        context.sendToPlayer(local);
    }

    static void placeInPlace(ModuleContext &context, const BlockPos &target, int slot, const ItemStack &held) {
        const auto runtimeId = context.world().player().runtimeId;
        PlayerActionPacket start;
        start.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        start.mAction = PlayerActionType::StartItemUseOn;
        start.mBlockPosition = {target.x, target.y, target.z};
        start.mResultPosition = {target.x, target.y, target.z};
        start.mFace = kBlockFaceUp;
        context.sendToServer(start);
        const auto lookup = context.blocks().blockAt(target.x, target.y, target.z);
        BlockSupport self;
        self.position = target;
        self.face = kBlockFaceUp;
        self.clicked = {0.5f, 0.5f, 0.5f};
        self.state = lookup.found() ? lookup.state : nullptr;
        self.networkId = lookup.networkId;
        context.sendToServer(placeTransaction(self, slot, held, context.world().player().position));
        PlayerActionPacket stop;
        stop.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        stop.mAction = PlayerActionType::StopItemUseOn;
        stop.mBlockPosition = {target.x, target.y, target.z};
        context.sendToServer(stop);
    }

    DecimalSetting &range_;
    std::optional<BlockPos> lastTarget_;
    Clock::time_point lastAt_{};
};

SOLAR_MODULE(AirPlace);

}
}
