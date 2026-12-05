#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <chrono>
#include <cmath>
#include <optional>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kVerticalVelocity = 0.52f;
constexpr float kHorizontalVelocity = 0.32f;
constexpr std::chrono::milliseconds kApplyInterval{50};

bool sneaking(const PlayerAuthInputPacket &input) {
    for (const auto flag : {PlayerAuthInputData::Sneaking, PlayerAuthInputData::SneakDown,
                            PlayerAuthInputData::PersistSneak, PlayerAuthInputData::StartSneaking,
                            PlayerAuthInputData::SneakPressedRaw, PlayerAuthInputData::SneakCurrentRaw}) {
        if (input.hasInputFlag(static_cast<int32_t>(flag))) {
            return true;
        }
    }
    return false;
}

class Jetpack final : public Module {
public:
    Jetpack() : Module({"jetpack", "Jetpack", ModuleCategory::Movement, "toggle jetpack"}) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &) override {
        lastApply_.reset();
    }

private:
    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        if (moduleEnabled(context, "fly") || moduleEnabled(context, "free_cam") || !sneaking(input)) {
            return false;
        }
        const auto now = Clock::now();
        if (lastApply_ && now - *lastApply_ < kApplyInterval) {
            return false;
        }
        lastApply_ = now;
        const auto direction = movementDirection(input.mRotation.y, input.mMotionX, input.mMotionY);
        Vector3f velocity{0.0f, kVerticalVelocity, 0.0f};
        if (std::hypot(direction.x, direction.z) > 0.0f) {
            velocity.x = direction.x * kHorizontalVelocity;
            velocity.z = direction.z * kHorizontalVelocity;
        }
        addInputFlag(input, PlayerAuthInputData::Jumping);
        addInputFlag(input, PlayerAuthInputData::WantUp);
        removeInputFlag(input, PlayerAuthInputData::WantDown);
        removeInputFlag(input, PlayerAuthInputData::WantDownSlow);
        setVelocity(context, velocity);
        return true;
    }

    std::optional<Clock::time_point> lastApply_;
};

SOLAR_MODULE(Jetpack);

}
}
