#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleRegistry.h"

namespace solar {
namespace {

class CpsCounter final : public Module {
public:
    CpsCounter()
        : Module({"cps_counter", "CPSCounter", ModuleCategory::Visual, "Shows your clicks per second."}) {
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (clientAttackTarget(event.context(), packet) != nullptr) {
                registerClick(event.context(), true);
            }
        });
    }
};

SOLAR_MODULE(CpsCounter);

}
}
