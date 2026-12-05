#include "solar/game/world/Movement.h"

#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleContext.h"

#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <array>
#include <cmath>

namespace solar {
namespace {

const std::string kNamespace = "minecraft:";
const std::array<const char *, 8> kPassableNames = {"short_grass", "tallgrass", "tall_grass", "fern",
                                                    "large_fern",  "deadbush",  "dead_bush",  "snow_layer"};
const std::array<const char *, 8> kPassableSuffixes = {"_flower",         "_sapling", "_torch",  "_button",
                                                       "_pressure_plate", "_rail",    "_carpet", "_vine"};
constexpr std::array<float, 3> kBodyOffsets = {-0.29f, 0.0f, 0.29f};
constexpr std::array<float, 2> kBodyHeights = {0.01f, 1.79f};
constexpr float kMinimumOffset = 0.0000001f;

bool endsWith(const std::string &text, const char *suffix) {
    const std::string tail(suffix);
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

int floored(float value) {
    return static_cast<int>(std::floor(value));
}

}

std::optional<std::string> blockNameAt(const BlockWorld &blocks, int x, int y, int z) {
    const auto lookup = blocks.blockAt(x, y, z);
    if (!lookup.found()) {
        return std::nullopt;
    }
    return lookup.state->name;
}

bool passableBlock(const std::optional<std::string> &name) {
    if (!name) {
        return false;
    }
    if (name->empty() || *name == "minecraft:air" || *name == "minecraft:cave_air" || *name == "minecraft:void_air") {
        return true;
    }
    const auto shortName = name->compare(0, kNamespace.size(), kNamespace) == 0 ? name->substr(kNamespace.size()) : *name;
    for (const char *passable : kPassableNames) {
        if (shortName == passable) {
            return true;
        }
    }
    for (const char *suffix : kPassableSuffixes) {
        if (endsWith(shortName, suffix)) {
            return true;
        }
    }
    return false;
}

bool liquidBlock(const std::string &name) {
    return name == "minecraft:water" || name == "minecraft:lava" || name == "minecraft:flowing_water" ||
           name == "minecraft:flowing_lava";
}

bool airOrUnknownBlock(const std::optional<std::string> &name) {
    return !name || name->empty() || *name == "minecraft:air";
}

bool clearBodyAt(const BlockWorld &blocks, const Vector3f &position) {
    for (const float x : kBodyOffsets) {
        for (const float z : kBodyOffsets) {
            for (const float y : kBodyHeights) {
                const auto name =
                    blockNameAt(blocks, floored(position.x + x), floored(position.y + y), floored(position.z + z));
                if (!name || (!passableBlock(name) && !liquidBlock(*name))) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool ridingVehicle(const PlayerAuthInputPacket &input) {
    return input.mHasPredictedVehicle && input.mPredictedVehicle != 0;
}

Vector3f movementDirection(float yawDegrees, float moveX, float moveZ) {
    const double yaw = yawDegrees * 3.14159265358979323846 / 180.0;
    const double x = moveX * std::cos(yaw) - moveZ * std::sin(yaw);
    const double z = moveZ * std::cos(yaw) + moveX * std::sin(yaw);
    const double length = std::hypot(x, z);
    if (length <= 0.0) {
        return {static_cast<float>(x), 0.0f, static_cast<float>(z)};
    }
    return {static_cast<float>(x / length), 0.0f, static_cast<float>(z / length)};
}

void applyMovementOffset(ModuleContext &context, PlayerAuthInputPacket &input, const Vector3f &offset, bool onGround) {
    if (offset.x * offset.x + offset.y * offset.y + offset.z * offset.z <= kMinimumOffset) {
        return;
    }
    input.mPosition = {input.mPosition.x + offset.x, input.mPosition.y + offset.y, input.mPosition.z + offset.z};
    input.mDelta = {input.mDelta.x + offset.x, input.mDelta.y + offset.y, input.mDelta.z + offset.z};
    MovePlayerPacket move;
    move.mRuntimeActorId = static_cast<int64_t>(context.world().player().runtimeId);
    move.mPosition = input.mPosition;
    move.mRotation = input.mRotation;
    move.mMode = MovePlayerMode::Normal;
    move.mOnGround = onGround;
    move.mTick = input.mTick;
    context.sendToPlayer(move);
}

void setVelocity(ModuleContext &context, const Vector3f &velocity) {
    const auto &player = context.world().player();
    SetActorMotionPacket motion;
    motion.mRuntimeActorId = player.runtimeId;
    motion.mMotion = velocity;
    motion.mTick = static_cast<uint64_t>(player.tick);
    context.sendToPlayer(motion);
}

}
