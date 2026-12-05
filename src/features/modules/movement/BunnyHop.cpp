#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cmath>

namespace solar {
namespace {

constexpr double kBaseVertical = 0.42;
constexpr double kBaseHorizontal = 0.215;
constexpr int64_t kCooldownTicks = 4;

class BunnyHop final : public Module {
public:
    BunnyHop()
        : Module({"bunny_hop", "BunnyHop", ModuleCategory::Movement, "Boosts your movement speed every time you jump."}),
          vertical_(decimal("vertical_mul", "Vertical Multiplier", 1.4, 0.0, 1000.0, 0.05)),
          horizontal_(decimal("horizontal_mul", "Horizontal Multiplier", 1.2, 0.0, 1000.0, 0.25)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            apply(event.context(), packet);
        });
    }

    void onDisable(ModuleContext &) override {
        lastTick_ = 0;
    }

private:
    void apply(ModuleContext &context, const PlayerAuthInputPacket &input) {
        if (moduleEnabled(context, "air_jump") || moduleEnabled(context, "jetpack") || moduleEnabled(context, "fly") ||
            moduleEnabled(context, "free_cam")) {
            return;
        }
        const bool pressed = input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::JumpPressedRaw)) ||
                             input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StartJumping));
        if (!pressed) {
            return;
        }
        if (lastTick_ != 0 && input.mTick - lastTick_ < kCooldownTicks) {
            return;
        }
        lastTick_ = input.mTick;
        const double vertical = std::max(vertical_.value(), 0.0);
        const double horizontal = std::max(horizontal_.value(), 0.0);
        const auto direction = movementDirection(input.mRotation.y, input.mMotionX, input.mMotionY);
        Vector3f velocity{0.0f, static_cast<float>(kBaseVertical * vertical), 0.0f};
        if (std::hypot(direction.x, direction.z) > 0.0) {
            velocity.x = static_cast<float>(direction.x * kBaseHorizontal * horizontal);
            velocity.z = static_cast<float>(direction.z * kBaseHorizontal * horizontal);
        }
        setVelocity(context, velocity);
    }

    DecimalSetting &vertical_;
    DecimalSetting &horizontal_;
    int64_t lastTick_ = 0;
};

SOLAR_MODULE(BunnyHop);

}
}
