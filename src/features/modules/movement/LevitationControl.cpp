#include "solar/core/ChatStyle.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <cstdint>
#include <string>

namespace solar {
namespace {

constexpr int32_t kLevitation = 24;
const std::string kCancel = "Cancel";

class LevitationControl final : public Module {
public:
    LevitationControl()
        : Module({"levitation_control", "LevitationControl", ModuleCategory::Movement,
                  "Lets you control or cancel levitation so you do not float away", false, {"antilevitation"}}),
          mode_(choice("mode", "Mode", {"Control", "Cancel"}, "Control")) {
        setForm(chat::gray() + "Keeps levitation from carrying you away.\n" + chat::gray() + "- " + chat::code('6') +
                    "Control" + chat::gray() + ": you only rise while holding jump\n" + chat::gray() + "- " +
                    chat::code('6') + "Cancel" + chat::gray() + ": levitation never lifts you",
                false);
        onServerPacket<MobEffectPacket>([this](MobEffectPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (packet.mRuntimeActorId != context.world().player().runtimeId || packet.mEffectId != kLevitation) {
                return;
            }
            event.cancel();
            if (packet.mEvent == MobEffectPacket::Event::Remove) {
                setClientLevitation(context, false);
            } else if (clientLevitating_) {
                context.sendToPlayer(packet);
            }
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            const bool wanted = mode_.value() != kCancel && serverLevitation(context) != nullptr &&
                                packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::JumpDown));
            setClientLevitation(context, wanted);
        });
    }

    void onEnable(ModuleContext &context) override {
        clientLevitating_ = true;
        setClientLevitation(context, false);
    }

    void onDisable(ModuleContext &context) override {
        setClientLevitation(context, serverLevitation(context) != nullptr);
    }

    void onSettingsChanged(ModuleContext &context) override {
        if (mode_.value() == kCancel) {
            setClientLevitation(context, false);
        }
    }

private:
    static const StatusEffect *serverLevitation(ModuleContext &context) {
        const auto &effects = context.world().player().effects;
        const auto found = effects.find(kLevitation);
        return found == effects.end() || found->second.durationTicks <= 0 ? nullptr : &found->second;
    }

    void setClientLevitation(ModuleContext &context, bool levitating) {
        if (levitating == clientLevitating_) {
            return;
        }
        const auto *server = serverLevitation(context);
        if (levitating && server == nullptr) {
            return;
        }
        MobEffectPacket packet;
        packet.mRuntimeActorId = context.world().player().runtimeId;
        packet.mEffectId = kLevitation;
        packet.mEvent = levitating ? MobEffectPacket::Event::Add : MobEffectPacket::Event::Remove;
        packet.mAmplifier = levitating ? server->amplifier : 0;
        packet.mParticles = levitating && server->particles;
        packet.mAmbient = levitating && server->ambient;
        packet.mDuration = levitating ? server->durationTicks : 0;
        packet.mTick = 0;
        context.sendToPlayer(packet);
        clientLevitating_ = levitating;
    }

    ChoiceSetting &mode_;
    bool clientLevitating_ = false;
};

SOLAR_MODULE(LevitationControl);

}
}
