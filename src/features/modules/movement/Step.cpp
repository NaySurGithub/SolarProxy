#include "solar/core/ChatStyle.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int64_t kCooldownTicks = 5;
constexpr float kMinimumMove = 0.01f;
constexpr double kForward = 0.55;
constexpr double kHorizontalSpeed = 0.32;
constexpr double kMaximumSpeed = 10.0;
constexpr double kExtraHeight = 0.15;
constexpr double kHalfWidth = 0.29;

int floored(double value) {
    return static_cast<int>(std::floor(value));
}

double fallArcHeight(double velocity) {
    double height = 0.0;
    while (velocity > 0.0) {
        height += velocity;
        velocity = 0.98 * (velocity - 0.08);
    }
    return height;
}

double velocityForHeight(double target) {
    double low = 0.0;
    double high = 5.0;
    for (int index = 0; index < 32; ++index) {
        const double middle = 0.5 * (low + high);
        if (target > fallArcHeight(middle)) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return high;
}

class Step final : public Module {
public:
    Step()
        : Module({"step", "Step", ModuleCategory::Movement, "Steps up blocks in front of you."}),
          height_(decimal("height", "Height (blocks)", 1.0, 1.0, 50.0, 0.5)) {
        setArrayInfo({"height"});
        setUsages({"<height>"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            apply(event.context(), packet);
        });
    }

    void onEnable(ModuleContext &) override {
        lastStepTick_ = 0;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return false;
        }
        try {
            size_t used = 0;
            std::stod(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        host->setSetting(*this, height_, arguments.front());
        context.message(chat::code('6') + trf(context, "{0} Height has been set to {1}!", {"Step", chat::code('6') + height_.valueText()}));
        return true;
    }

private:
    void apply(ModuleContext &context, const PlayerAuthInputPacket &input) {
        const float moveX = input.mMotionX;
        const float moveZ = input.mMotionY;
        if (moveX * moveX + moveZ * moveZ <= kMinimumMove) {
            return;
        }
        const auto &player = context.world().player();
        if (!player.onGround || player.tick - lastStepTick_ < kCooldownTicks) {
            return;
        }
        const auto direction = movementDirection(input.mRotation.y, moveX, moveZ);
        const auto &position = player.position;
        const double height = requiredHeight(context, position, direction);
        if (height <= 0.0) {
            return;
        }
        if (!input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::HorizontalCollision)) && height > 1.0) {
            return;
        }
        if (obstructed(context, position, direction, height)) {
            return;
        }
        lastStepTick_ = player.tick;
        double x = direction.x * kHorizontalSpeed;
        double y = velocityForHeight(height + kExtraHeight);
        double z = direction.z * kHorizontalSpeed;
        const double length = std::sqrt(x * x + y * y + z * z);
        if (length > kMaximumSpeed) {
            x *= kMaximumSpeed / length;
            y *= kMaximumSpeed / length;
            z *= kMaximumSpeed / length;
        }
        setVelocity(context, {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)});
    }

    double requiredHeight(ModuleContext &context, const Vector3f &position, const Vector3f &direction) const {
        const double maximum = height_.value();
        if (maximum < 1.0) {
            return 0.0;
        }
        const auto &blocks = context.blocks();
        const int x = floored(position.x + direction.x * kForward);
        const int z = floored(position.z + direction.z * kForward);
        const int feet = floored(position.y);
        if (airOrUnknownBlock(blockNameAt(blocks, x, feet, z))) {
            return 0.0;
        }
        const int limit = static_cast<int>(std::ceil(maximum));
        for (int layer = 1; layer <= limit; ++layer) {
            if (airOrUnknownBlock(blockNameAt(blocks, x, feet + layer, z))) {
                return layer <= maximum ? static_cast<double>(layer) : 0.0;
            }
        }
        return 0.0;
    }

    static bool obstructed(ModuleContext &context, const Vector3f &position, const Vector3f &direction,
                           double height) {
        const double destinationX = position.x + direction.x * kForward;
        const double destinationY = position.y + height + 0.01;
        const double destinationZ = position.z + direction.z * kForward;
        for (const double x : {destinationX - kHalfWidth, destinationX + kHalfWidth}) {
            for (const double y : {destinationY + 0.01, destinationY + 1.79}) {
                for (const double z : {destinationZ - kHalfWidth, destinationZ + kHalfWidth}) {
                    if (!airOrUnknownBlock(blockNameAt(context.blocks(), floored(x), floored(y), floored(z)))) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    DecimalSetting &height_;
    int64_t lastStepTick_ = 0;
};

SOLAR_MODULE(Step);

}
}
