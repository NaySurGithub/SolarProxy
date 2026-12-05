#include "solar/game/world/Abilities.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/UpdateAbilitiesPacket.h"

namespace solar {
namespace {

class CreativeFly final : public Module {
public:
    CreativeFly()
        : Module({"creative_fly", "CreativeFly", ModuleCategory::Movement, "Lets you fly like in creative mode."}) {
        onServerPacket<UpdateAbilitiesPacket>([](UpdateAbilitiesPacket &packet, PacketEvent &event) {
            applyAbilityOverrides(event.context(), packet.mAbilities);
            event.markModified();
        });
    }

    void onEnable(ModuleContext &context) override {
        updateAbilities(context);
    }

    void onDisable(ModuleContext &context) override {
        updateAbilities(context);
    }
};

SOLAR_MODULE(CreativeFly);

}
}
