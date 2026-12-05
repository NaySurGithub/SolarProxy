#pragma once

#include "solar/game/world/MovementConstants.h"

#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <optional>
#include <string>

namespace solar {

inline constexpr float kDefaultEntityWidth = 0.6f;
inline constexpr float kDefaultEntityHeight = 1.8f;
inline constexpr int32_t kEntityFlagsKey = 0;
inline constexpr int32_t kEntityVariantKey = 2;
inline constexpr int32_t kEntityNameKey = 4;
inline constexpr int32_t kEntityOwnerKey = 5;
inline constexpr int32_t kEntityPlayerFlagsKey = 26;
inline constexpr int32_t kEntityScaleKey = 38;
inline constexpr int32_t kEntityMarkVariantKey = 43;
inline constexpr int32_t kEntityNameRawTextKey = 81;
inline constexpr int32_t kEntityWidthKey = 53;
inline constexpr int32_t kEntityHeightKey = 54;
inline constexpr int32_t kEntityFlagsTwoKey = 92;
inline constexpr int32_t kEntitySkinIdKey = 104;

enum class EntityKind {
    Player,
    Item,
    Actor
};

float distance(const Vector3f &left, const Vector3f &right);

struct Entity {
    uint64_t runtimeId = 0;
    int64_t uniqueId = 0;
    EntityKind kind = EntityKind::Actor;
    std::string identifier;
    std::string name;
    std::string nameTag;
    std::string itemName;
    int itemCount = 0;
    int64_t flags = 0;
    int64_t flagsTwo = 0;
    int64_t ownerUniqueId = 0;
    float width = kDefaultEntityWidth;
    float height = kDefaultEntityHeight;
    Vector3f position;
    float pitch = 0.0f;
    float yaw = 0.0f;
    float headYaw = 0.0f;
    Vector3f velocity;
    bool onGround = false;
    std::optional<float> health;
    std::optional<float> maxHealth;

    bool isPlayer() const;
    Vector3f feetPosition() const;
};

}
