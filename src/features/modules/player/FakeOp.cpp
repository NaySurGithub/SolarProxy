#include "solar/game/world/Abilities.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/UpdateAbilitiesPacket.h"

namespace solar {
namespace {

class FakeOp final : public Module {
public:
    FakeOp() : Module({"fake_op", "FakeOP", ModuleCategory::Player, "Shows operator permissions locally."}) {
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

SOLAR_MODULE(FakeOp);

}
}
