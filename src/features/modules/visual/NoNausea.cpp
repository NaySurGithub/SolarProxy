#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/MobEffectPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr int32_t kNausea = 9;

class NoNausea final : public Module {
public:
    NoNausea() : Module({"no_nausea", "NoNausea", ModuleCategory::Visual, "Hides the nausea effect."}) {
        onServerPacket<MobEffectPacket>([](MobEffectPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId == event.context().world().player().runtimeId && packet.mEffectId == kNausea) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        MobEffectPacket remove;
        remove.mRuntimeActorId = context.world().player().runtimeId;
        remove.mEvent = MobEffectPacket::Event::Remove;
        remove.mEffectId = kNausea;
        remove.mAmplifier = 0;
        remove.mParticles = false;
        remove.mAmbient = false;
        remove.mDuration = 0;
        remove.mTick = 0;
        context.sendToPlayer(remove);
    }

    void onDisable(ModuleContext &context) override {
        const auto &player = context.world().player();
        const auto server = player.effects.find(kNausea);
        if (server == player.effects.end()) {
            return;
        }
        MobEffectPacket restore;
        restore.mRuntimeActorId = player.runtimeId;
        restore.mEvent = MobEffectPacket::Event::Add;
        restore.mEffectId = kNausea;
        restore.mAmplifier = server->second.amplifier;
        restore.mParticles = server->second.particles;
        restore.mAmbient = server->second.ambient;
        restore.mDuration = server->second.durationTicks;
        restore.mTick = 0;
        context.sendToPlayer(restore);
    }
};

SOLAR_MODULE(NoNausea);

}
}
