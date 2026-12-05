#include "solar/game/world/PlayerRotation.h"

#include "solar/game/world/Combat.h"

#include <cmath>

namespace solar {

void applyPlayerRotation(PlayerAuthInputPacket &input, double yaw, double pitch) {
    constexpr double kPi = 3.14159265358979323846;
    const double radians = (input.mRotation.y - yaw) * kPi / 180.0;
    const double sin = std::sin(radians);
    const double cos = std::cos(radians);
    const auto rotate = [sin, cos](float &x, float &z) {
        const double rotatedX = x * cos - z * sin;
        const double rotatedZ = x * sin + z * cos;
        x = static_cast<float>(rotatedX);
        z = static_cast<float>(rotatedZ);
    };
    rotate(input.mMotionX, input.mMotionY);
    rotate(input.mAnalogMoveVectorX, input.mAnalogMoveVectorY);
    rotate(input.mRawMoveVectorX, input.mRawMoveVectorY);

    input.mRotation = {static_cast<float>(pitch), static_cast<float>(yaw), static_cast<float>(yaw)};
    input.mInteractRotationX = static_cast<float>(pitch);
    input.mInteractRotationY = static_cast<float>(yaw);
    const auto direction = lookDirection(yaw, pitch);
    input.mCameraOrientation = {static_cast<float>(direction.x), static_cast<float>(direction.y),
                                static_cast<float>(direction.z)};
}

}
