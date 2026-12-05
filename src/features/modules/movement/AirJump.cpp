#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <chrono>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kJumpVelocity = 0.42f;
constexpr std::chrono::milliseconds kDebounce{100};

class AirJump final : public Module {
public:
    AirJump() : Module({"air_jump", "AirJump", ModuleCategory::Movement, "Lets you jump again while in the air."}) {
        setForm(chat::gray() + "Lets you jump again while you are in the air.\n" + chat::gray() + chat::red() +
                    "A jump out of nowhere is one of the easiest things to flag.\n" + chat::gray() + "Shortcut: " +
                    chat::code('6') + ".airjump",
                false);
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            apply(event.context(), packet);
        });
    }

    void onEnable(ModuleContext &) override {
        armed_ = true;
        lastJump_ = {};
    }

private:
    void apply(ModuleContext &context, const PlayerAuthInputPacket &packet) {
        if (moduleEnabled(context, "fly") || moduleEnabled(context, "jetpack") || moduleEnabled(context, "free_cam")) {
            armed_ = true;
            return;
        }
        const bool pressed = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::JumpPressedRaw)) ||
                             packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StartJumping));
        const bool released = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::JumpReleasedRaw));
        const auto now = Clock::now();
        if (lastJump_ == Clock::time_point{} || released) {
            armed_ = true;
        }
        const auto &player = context.world().player();
        if (!pressed || player.onGround || !armed_ || now - lastJump_ < kDebounce) {
            return;
        }
        lastJump_ = now;
        armed_ = false;
        SetActorMotionPacket motion;
        motion.mRuntimeActorId = player.runtimeId;
        motion.mMotion = {packet.mDelta.x, kJumpVelocity, packet.mDelta.z};
        motion.mTick = static_cast<uint64_t>(player.tick);
        context.sendToPlayer(motion);
    }

    bool armed_ = true;
    Clock::time_point lastJump_{};
};

SOLAR_MODULE(AirJump);

}
}
