#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/TextPacket.h"

namespace solar {
namespace {

void hideOverlay(ModuleContext &context) {
    TextPacket packet;
    packet.mType = TextPacket::Type::Tip;
    packet.mNeedsTranslation = false;
    packet.mMessage = " ";
    context.sendToPlayer(packet);
}

class Ghost final : public Module {
public:
    Ghost()
        : Module({"ghost", "Ghost", ModuleCategory::World,
                  "Hides every trace of Solar from your screen: messages, commands and overlays."}) {
    }

    void onEnable(ModuleContext &context) override {
        context.refreshCommands();
        hideOverlay(context);
    }

    void onDisable(ModuleContext &context) override {
        context.refreshCommands();
    }
};

SOLAR_MODULE(Ghost);

}
}
