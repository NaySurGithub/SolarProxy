#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"

#include <optional>
#include <string>

namespace solar {
namespace {

constexpr int kBlockingFlag = 72;

bool blocking(const Entity &entity) {
    return (entity.flagsTwo >> (kBlockingFlag - 64)) & 1;
}

bool isAxe(const ItemStack &item) {
    const auto identifier = itemIdentifier(item);
    return item.mCount > 0 && identifier.size() > 4 && identifier.compare(identifier.size() - 4, 4, "_axe") == 0;
}

class ShieldDisabler final : public Module {
public:
    ShieldDisabler()
        : Module({"shield_disabler", "ShieldDisabler", ModuleCategory::Combat,
                  "Hits players holding up a shield with your axe to disable the shield.", false, {"sd"}}),
          blockingOnly_(toggle("blocking_only", "Only When Blocking", true)) {
        blockingOnly_.setHint("Off: every hit on a player is made with the axe");
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            const auto *target = clientAttackTarget(event.context(), packet);
            if (target != nullptr && attackWithAxe(event.context(), *target)) {
                event.cancel();
            }
        });
    }

private:
    static std::optional<int> axeSlot(ModuleContext &context) {
        static const char *const kTiers[] = {"netherite", "diamond", "iron", "copper", "stone", "golden", "wooden"};
        auto &inventory = context.inventory();
        for (const char *tier : kTiers) {
            const std::string wanted = std::string("minecraft:") + tier + "_axe";
            if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, [&](const ItemStack &item) {
                    return item.mCount > 0 && itemIdentifier(item) == wanted;
                })) {
                return slot;
            }
        }
        return inventory.findSlot(0, Inventory::kHotbarSize, isAxe);
    }

    bool attackWithAxe(ModuleContext &context, const Entity &target) {
        if (!target.isPlayer() || (blockingOnly_.value() && !blocking(target))) {
            return false;
        }
        auto &inventory = context.inventory();
        const int current = inventory.selectedSlot();
        if (current >= Inventory::kHotbarSize || isAxe(inventory.heldItem())) {
            return false;
        }
        const auto slot = axeSlot(context);
        if (!slot) {
            return false;
        }
        registerClick(context, true);
        markCombatTarget(context, target);
        inventory.equip(*slot, true);
        sendAttack(context, target);
        inventory.equip(current, true);
        return true;
    }

    ToggleSetting &blockingOnly_;
};

SOLAR_MODULE(ShieldDisabler);

}
}
