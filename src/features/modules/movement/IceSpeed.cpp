#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr double kNormalSpeed = 0.215;
constexpr float kMinimumMove = 0.01f;
constexpr float kEyeHeight = 1.62f;

bool ice(const std::optional<std::string> &name) {
    return name && (*name == "minecraft:ice" || *name == "minecraft:packed_ice" || *name == "minecraft:blue_ice" ||
                    *name == "minecraft:frosted_ice");
}

class IceSpeed final : public Module {
public:
    IceSpeed()
        : Module({"ice_speed", "IceSpeed", ModuleCategory::Movement, "accelerate while moving on ice"}),
          acceleration_(decimal("acceleration", "Acceleration", 0.03, 0.0, 0.5, 0.01)),
          maximum_(decimal("maximum", "Maximum Speed", 0.8, 0.2, 3.0, 0.05)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &) override {
        currentSpeed_ = 0.0;
    }

private:
    static bool standingOnIce(ModuleContext &context, const Vector3f &position) {
        const int y = static_cast<int>(std::floor(position.y - 0.05));
        for (const double x : {-0.2, 0.0, 0.2}) {
            for (const double z : {-0.2, 0.0, 0.2}) {
                if (ice(blockNameAt(context.blocks(), static_cast<int>(std::floor(position.x + x)), y,
                                    static_cast<int>(std::floor(position.z + z))))) {
                    return true;
                }
            }
        }
        return false;
    }

    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        const float moveX = input.mMotionX;
        const float moveZ = input.mMotionY;
        if (ridingVehicle(input) || moduleEnabled(context, "free_cam") || moveX * moveX + moveZ * moveZ <= kMinimumMove ||
            !standingOnIce(context, {input.mPosition.x, input.mPosition.y - kEyeHeight, input.mPosition.z})) {
            currentSpeed_ = 0.0;
            return false;
        }
        const auto direction = movementDirection(input.mRotation.y, moveX, moveZ);
        const double acceleration = std::min(std::max(acceleration_.value(), 0.0), 0.5);
        const double maximum = std::min(std::max(maximum_.value(), kNormalSpeed), 3.0);
        const double currentDelta = std::hypot(input.mDelta.x, input.mDelta.z);
        currentSpeed_ = std::max({currentSpeed_, currentDelta, kNormalSpeed});
        currentSpeed_ = std::min(currentSpeed_ + acceleration, maximum);
        const double extra = std::max(currentSpeed_ - currentDelta, 0.0);
        applyMovementOffset(context, input,
                            {static_cast<float>(direction.x * extra), 0.0f, static_cast<float>(direction.z * extra)},
                            true);
        return true;
    }

    DecimalSetting &acceleration_;
    DecimalSetting &maximum_;
    double currentSpeed_ = 0.0;
};

SOLAR_MODULE(IceSpeed);

}
}
