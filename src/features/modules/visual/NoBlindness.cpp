#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/MobEffectPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr int32_t kBlindness = 15;

class NoBlindness final : public Module {
public:
    NoBlindness() : Module({"no_blindness", "NoBlindness", ModuleCategory::Visual, "Hides the blindness effect."}) {
        onServerPacket<MobEffectPacket>([](MobEffectPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId == event.context().world().player().runtimeId && packet.mEffectId == kBlindness) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        MobEffectPacket remove;
        remove.mRuntimeActorId = context.world().player().runtimeId;
        remove.mEvent = MobEffectPacket::Event::Remove;
        remove.mEffectId = kBlindness;
        remove.mAmplifier = 0;
        remove.mParticles = false;
        remove.mAmbient = false;
        remove.mDuration = 0;
        remove.mTick = 0;
        context.sendToPlayer(remove);
    }

    void onDisable(ModuleContext &context) override {
        const auto &player = context.world().player();
        const auto server = player.effects.find(kBlindness);
        if (server == player.effects.end()) {
            return;
        }
        MobEffectPacket restore;
        restore.mRuntimeActorId = player.runtimeId;
        restore.mEvent = MobEffectPacket::Event::Add;
        restore.mEffectId = kBlindness;
        restore.mAmplifier = server->second.amplifier;
        restore.mParticles = server->second.particles;
        restore.mAmbient = server->second.ambient;
        restore.mDuration = server->second.durationTicks;
        restore.mTick = 0;
        context.sendToPlayer(restore);
    }
};

SOLAR_MODULE(NoBlindness);

}
}
