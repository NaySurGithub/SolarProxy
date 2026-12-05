#pragma once

#include "Core/Math/Vector3f.h"

#include <optional>
#include <string>

class PlayerAuthInputPacket;

namespace solar {

class BlockWorld;
class ModuleContext;

std::optional<std::string> blockNameAt(const BlockWorld &blocks, int x, int y, int z);
bool passableBlock(const std::optional<std::string> &name);
bool liquidBlock(const std::string &name);
bool airOrUnknownBlock(const std::optional<std::string> &name);
bool clearBodyAt(const BlockWorld &blocks, const Vector3f &position);

bool ridingVehicle(const PlayerAuthInputPacket &input);
Vector3f movementDirection(float yawDegrees, float moveX, float moveZ);
void applyMovementOffset(ModuleContext &context, PlayerAuthInputPacket &input, const Vector3f &offset, bool onGround);
void setVelocity(ModuleContext &context, const Vector3f &velocity);

}
