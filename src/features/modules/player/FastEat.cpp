#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"

namespace solar {
namespace {

constexpr int32_t kConsumeAction = 1;

class FastEat final : public Module {
public:
    FastEat() : Module({"fast_eat", "FastEat", ModuleCategory::Player, "eat food instantly"}) {
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType != InventoryTransactionType::ItemUse ||
                packet.mActionType != static_cast<int32_t>(BlockUseKind::ClickAir)) {
                return;
            }
            const auto name = itemIdentifier(packet.mItemInHand);
            if (!foodItem(name) && !goldenAppleItem(name)) {
                return;
            }
            auto &context = event.context();
            context.sendToServer(packet);
            auto release =
                releaseItemTransaction(packet.mHotbarSlot, packet.mItemInHand, context.world().player().position);
            release.mActionType = kConsumeAction;
            context.sendToServer(release);
            context.flushServer();
            event.cancel();
        });
    }
};

SOLAR_MODULE(FastEat);

}
}
