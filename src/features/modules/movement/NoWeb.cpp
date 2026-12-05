#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cmath>

namespace solar {
namespace {

constexpr double kNormalSpeed = 0.215;
constexpr double kClimbSpeed = 0.12;

int floored(double value) {
    return static_cast<int>(std::floor(value));
}

class NoWeb final : public Module {
public:
    NoWeb() : Module({"no_web", "NoWeb", ModuleCategory::Movement, "remove cobweb movement slowdown"}) {
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

private:
    static bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        if (ridingVehicle(input) || moduleEnabled(context, "free_cam") ||
            !insideCobweb(context, context.world().player().feetPosition())) {
            return false;
        }
        const auto direction = movementDirection(input.mRotation.y, input.mMotionX, input.mMotionY);
        const double currentSpeed = std::hypot(input.mDelta.x, input.mDelta.z);
        const double extra = std::max(kNormalSpeed - currentSpeed, 0.0);
        Vector3f offset{static_cast<float>(direction.x * extra), 0.0f, static_cast<float>(direction.z * extra)};
        if (input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::Jumping)) ||
            input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::JumpPressedRaw))) {
            offset.y = static_cast<float>(std::max(kClimbSpeed - input.mDelta.y, 0.0));
        }
        applyMovementOffset(context, input, offset, false);
        return true;
    }

    static bool insideCobweb(ModuleContext &context, const Vector3f &position) {
        for (const double x : {-0.29, 0.0, 0.29}) {
            for (const double z : {-0.29, 0.0, 0.29}) {
                for (const double y : {0.1, 0.9, 1.7}) {
                    const auto name = blockNameAt(context.blocks(), floored(position.x + x), floored(position.y + y),
                                                  floored(position.z + z));
                    if (name && (*name == "minecraft:web" || *name == "minecraft:cobweb")) {
                        return true;
                    }
                }
            }
        }
        return false;
    }
};

SOLAR_MODULE(NoWeb);

}
}
