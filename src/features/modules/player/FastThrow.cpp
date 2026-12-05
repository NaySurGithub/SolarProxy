#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <set>
#include <string>

namespace solar {
namespace {

constexpr int kMaximumEmits = 4;
const std::set<std::string> kThrowables = {"minecraft:ender_pearl",      "minecraft:snowball",
                                           "minecraft:egg",              "minecraft:splash_potion",
                                           "minecraft:lingering_potion", "minecraft:experience_bottle",
                                           "minecraft:wind_charge"};

class FastThrow final : public Module {
public:
    FastThrow()
        : Module({"fast_throw", "FastThrow", ModuleCategory::Player,
                  "Throws pearls, snowballs, eggs, potions and wind charges faster.", false, {"fthrow"}}) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &, PacketEvent &event) {
            emit(event.context());
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &) {
            if (packet.mTransactionType != InventoryTransactionType::ItemUse ||
                packet.mActionType != static_cast<int32_t>(BlockUseKind::ClickAir) ||
                kThrowables.count(itemIdentifier(packet.mItemInHand)) == 0) {
                return;
            }
            active_ = true;
            slot_ = packet.mHotbarSlot;
            item_ = packet.mItemInHand;
            count_ = 0;
        });
    }

    void onDisable(ModuleContext &) override {
        active_ = false;
    }

private:
    void emit(ModuleContext &context) {
        if (!active_) {
            return;
        }
        if (context.inventory().selectedSlot() != slot_ || ++count_ > kMaximumEmits) {
            active_ = false;
            return;
        }
        context.sendToServer(clickAirTransaction(slot_, item_, context.world().player().position));
    }

    bool active_ = false;
    int slot_ = 0;
    ItemStack item_;
    int count_ = 0;
};

SOLAR_MODULE(FastThrow);

}
}
