#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cmath>

namespace solar {
namespace {

constexpr float kMinimumMove = 0.01f;

int floored(double value) {
    return static_cast<int>(std::floor(value));
}

class Spider final : public Module {
public:
    Spider()
        : Module({"spider", "Spider", ModuleCategory::Movement, "climb walls while moving into them"}),
          speed_(decimal("speed", "Climb Speed", 0.2, 0.05, 1.0, 0.05)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

private:
    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) const {
        if (ridingVehicle(input) || moduleEnabled(context, "fly") || moduleEnabled(context, "jetpack") ||
            moduleEnabled(context, "free_cam")) {
            return false;
        }
        const float moveX = input.mMotionX;
        const float moveZ = input.mMotionY;
        if (moveX * moveX + moveZ * moveZ <= kMinimumMove) {
            return false;
        }
        const auto direction = movementDirection(input.mRotation.y, moveX, moveZ);
        const auto position = input.mPosition;
        if (!input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::HorizontalCollision)) &&
            !touchesWall(context, position, direction)) {
            return false;
        }
        const float speed = static_cast<float>(std::min(std::max(speed_.value(), 0.01), 1.0));
        if (!clearBodyAt(context.blocks(), {position.x, position.y + speed, position.z})) {
            return false;
        }
        applyMovementOffset(context, input, {0.0f, speed, 0.0f}, false);
        return true;
    }

    static bool touchesWall(ModuleContext &context, const Vector3f &position, const Vector3f &direction) {
        if (direction.x * direction.x + direction.z * direction.z == 0.0f) {
            return false;
        }
        for (const double distance : {0.35, 0.55}) {
            for (const double height : {0.2, 1.0, 1.6}) {
                const auto name = blockNameAt(context.blocks(), floored(position.x + direction.x * distance),
                                              floored(position.y + height), floored(position.z + direction.z * distance));
                if (name && !passableBlock(name) && !liquidBlock(*name)) {
                    return true;
                }
            }
        }
        return false;
    }

    DecimalSetting &speed_;
};

SOLAR_MODULE(Spider);

}
}
