#include "solar/game/world/BlockActions.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace solar {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kJumpVelocity = 0.42f;
constexpr float kSprintJumpBoost = 0.2f;

class AutoJumpReset final : public Module {
public:
    AutoJumpReset()
        : Module({"auto_jump_reset", "AutoJumpReset", ModuleCategory::Combat,
                  "Jumps the moment you take knockback to reduce it.", false, {"jumpreset", "jr"}}),
          chance_(integer("chance", "Chance (%)", 100, 0, 100)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            sprinting_ = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::Sprinting));
            yaw_ = packet.mRotation.y;
            if (!pending_) {
                return;
            }
            pending_ = false;
            addInputFlag(packet, PlayerAuthInputData::StartJumping);
            addInputFlag(packet, PlayerAuthInputData::Jumping);
            addInputFlag(packet, PlayerAuthInputData::JumpDown);
            event.markModified();
        });
        onServerPacket<SetActorMotionPacket>([this](SetActorMotionPacket &packet, PacketEvent &event) {
            const auto &player = event.context().world().player();
            if (packet.mRuntimeActorId != player.runtimeId || !player.onGround || packet.mMotion.y <= 0.0f ||
                !roll()) {
                return;
            }
            packet.mMotion.y = std::max(packet.mMotion.y, kJumpVelocity);
            if (sprinting_) {
                const double radians = yaw_ * kPi / 180.0;
                packet.mMotion.x += static_cast<float>(-std::sin(radians) * kSprintJumpBoost);
                packet.mMotion.z += static_cast<float>(std::cos(radians) * kSprintJumpBoost);
            }
            pending_ = true;
            event.markModified();
        });
    }

    void onEnable(ModuleContext &) override {
        pending_ = false;
    }

private:
    bool roll() {
        if (chance_.value() >= 100) {
            return true;
        }
        return std::uniform_int_distribution<int>(1, 100)(random_) <= chance_.value();
    }

    IntegerSetting &chance_;
    std::mt19937 random_{std::random_device{}()};
    bool pending_ = false;
    bool sprinting_ = false;
    float yaw_ = 0.0f;
};

SOLAR_MODULE(AutoJumpReset);

}
}
