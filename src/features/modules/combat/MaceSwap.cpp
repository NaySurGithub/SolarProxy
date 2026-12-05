#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"

namespace solar {
namespace {

class MaceSwap final : public Module {
public:
    MaceSwap()
        : Module({"mace_swap", "MaceSwap", ModuleCategory::Combat,
                  "Attacks with the mace from your hotbar when you hit an entity while falling, then switches back."}) {
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            const auto *target = clientAttackTarget(event.context(), packet);
            if (target != nullptr && maceSwapAttack(event.context(), *target)) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        locked_ = moduleEnabled(context, "mace_damage");
        if (locked_) {
            context.message(chat::red() + trf(context, "Disable {0} first.", {"MaceDamage"}));
        }
    }

    void onTick(ModuleContext &context) override {
        if (!locked_) {
            return;
        }
        locked_ = false;
        if (auto *host = context.moduleHost()) {
            host->setEnabled(*this, false);
        }
    }

private:
    bool locked_ = false;
};

SOLAR_MODULE(MaceSwap);

}
}
