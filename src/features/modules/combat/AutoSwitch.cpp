#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <cstdint>

namespace solar {
namespace {

class AutoSwitch final : public Module {
public:
    AutoSwitch()
        : Module({"auto_switch", "AutoSwitch", ModuleCategory::Combat, "Switches hotbar slots after attacking.", false,
                  {"aswitch"}}),
          slot1_(integer("slot1", "Slot 1 (1-9)", 1, 1, 9)), slot2_(integer("slot2", "Slot 2 (1-9)", 2, 1, 9)),
          hitsPerSwitch_(integer("hits_per_switch", "Hits Per Switch", 1, 1, 10)) {
        setForm(chat::code('q') + "Shortcuts: " + chat::code('p') + "/autoswitch on, /autoswitch off", false);
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (clientAttackTarget(event.context(), packet) != nullptr) {
                afterAttack(event.context(), packet.mHotbarSlot);
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        hits_ = 0;
        cursor_ = context.automation().attackSerial;
    }

    void onDisable(ModuleContext &) override {
        hits_ = 0;
    }

    void onSettingsChanged(ModuleContext &) override {
        hits_ = 0;
    }

    void onClickTick(ModuleContext &context) override {
        for (const auto &attack : attacksSince(context, cursor_)) {
            afterAttack(context, attack.slot);
        }
    }

private:
    void afterAttack(ModuleContext &context, int currentSlot) {
        const int hitsPerSwitch = hitsPerSwitch_.value();
        if (hitsPerSwitch <= 0 || ++hits_ % hitsPerSwitch != 0) {
            return;
        }
        const int first = std::clamp(slot1_.value(), 1, 9) - 1;
        const int second = std::clamp(slot2_.value(), 1, 9) - 1;
        const int target = currentSlot == first ? second : first;
        if (currentSlot != target) {
            context.inventory().equip(target, true);
        }
    }

    IntegerSetting &slot1_;
    IntegerSetting &slot2_;
    IntegerSetting &hitsPerSwitch_;
    int64_t hits_ = 0;
    uint64_t cursor_ = 0;
};

SOLAR_MODULE(AutoSwitch);

}
}
