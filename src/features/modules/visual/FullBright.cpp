#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <cstdint>
#include <limits>

namespace solar {
namespace {

constexpr int32_t kNightVision = 16;
constexpr int32_t kInfiniteDuration = std::numeric_limits<int32_t>::max();

class FullBright final : public Module {
public:
    FullBright()
        : Module({"full_bright", "FullBright", ModuleCategory::Visual,
                  "Lights up everything around you with a permanent night vision only you can see", false, {"fb"}}) {
        onServerPacket<MobEffectPacket>([](MobEffectPacket &packet, PacketEvent &event) {
            const auto &player = event.context().world().player();
            if (packet.mRuntimeActorId == player.runtimeId && packet.mEffectId == kNightVision) {
                event.cancel();
            }
        });
        onServerPacket<RespawnPacket>([this](RespawnPacket &, PacketEvent &) {
            applied_ = false;
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) {
            applied_ = false;
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) {
            applied_ = false;
        });
    }

    void onEnable(ModuleContext &context) override {
        apply(context);
    }

    void onDisable(ModuleContext &context) override {
        applied_ = false;
        const auto &player = context.world().player();
        MobEffectPacket remove;
        remove.mRuntimeActorId = player.runtimeId;
        remove.mEvent = MobEffectPacket::Event::Remove;
        remove.mEffectId = kNightVision;
        remove.mAmplifier = 0;
        remove.mParticles = false;
        remove.mAmbient = false;
        remove.mDuration = 0;
        remove.mTick = 0;
        context.sendToPlayer(remove);
        const auto server = player.effects.find(kNightVision);
        if (server == player.effects.end()) {
            return;
        }
        MobEffectPacket restore;
        restore.mRuntimeActorId = player.runtimeId;
        restore.mEvent = MobEffectPacket::Event::Add;
        restore.mEffectId = kNightVision;
        restore.mAmplifier = server->second.amplifier;
        restore.mParticles = server->second.particles;
        restore.mAmbient = server->second.ambient;
        restore.mDuration = server->second.durationTicks;
        restore.mTick = 0;
        context.sendToPlayer(restore);
    }

    void onTick(ModuleContext &context) override {
        if (!applied_ && context.world().player().initialized) {
            apply(context);
        }
    }

private:
    void apply(ModuleContext &context) {
        const auto &player = context.world().player();
        if (!player.initialized) {
            return;
        }
        MobEffectPacket effect;
        effect.mRuntimeActorId = player.runtimeId;
        effect.mEvent = MobEffectPacket::Event::Add;
        effect.mEffectId = kNightVision;
        effect.mAmplifier = 0;
        effect.mParticles = false;
        effect.mAmbient = false;
        effect.mDuration = kInfiniteDuration;
        effect.mTick = 0;
        context.sendToPlayer(effect);
        applied_ = true;
    }

    bool applied_ = false;
};

SOLAR_MODULE(FullBright);

}
}
