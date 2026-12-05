#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerFogPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <string>
#include <vector>

namespace solar {
namespace {

const std::string kNoFog = "solar:no_fog";

class NoFog final : public Module {
public:
    NoFog()
        : Module({"no_fog", "NoFog", ModuleCategory::Visual,
                  "Removes fog in the air, water, lava, rain and powder snow"}) {
        onServerPacket<PlayerFogPacket>([this](PlayerFogPacket &packet, PacketEvent &event) {
            serverStack_ = packet.mFogStack;
            packet.mFogStack.push_back(kNoFog);
            event.markModified();
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) {
            serverStack_.clear();
            pending_ = true;
        });
    }

    void onEnable(ModuleContext &context) override {
        send(context, true);
    }

    void onDisable(ModuleContext &context) override {
        pending_ = false;
        send(context, false);
    }

    void onTick(ModuleContext &context) override {
        if (pending_ && context.world().player().initialized) {
            pending_ = false;
            send(context, true);
        }
    }

private:
    void send(ModuleContext &context, bool withOurs) const {
        PlayerFogPacket packet;
        packet.mFogStack = serverStack_;
        if (withOurs) {
            packet.mFogStack.push_back(kNoFog);
        }
        context.sendToPlayer(packet);
    }

    std::vector<std::string> serverStack_;
    bool pending_ = false;
};

SOLAR_MODULE(NoFog);

}
}
