#pragma once

#include "solar/game/world/Entity.h"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace solar {

enum class Dimension {
    Overworld = 0,
    Nether = 1,
    End = 2
};

std::string_view toString(Dimension dimension);

struct StatusEffect {
    int amplifier = 0;
    int durationTicks = 0;
    bool particles = true;
    bool ambient = false;
};

struct PlayerState {
    uint64_t runtimeId = 0;
    int64_t uniqueId = 0;
    std::string name;
    std::string xuid;
    Vector3f position;
    float pitch = 0.0f;
    float yaw = 0.0f;
    float headYaw = 0.0f;
    Vector3f velocity;
    bool onGround = false;
    bool gliding = false;
    double fallDistance = 0.0;
    bool airborne = false;
    double lastDeltaY = 0.0;
    std::vector<int32_t> inputFlags;
    std::string serverNameTag;
    int32_t inputLocks = 0;
    int64_t tick = 0;
    int dimensionId = 0;
    int gameMode = 0;
    float health = 20.0f;
    float maxHealth = 20.0f;
    float hunger = 20.0f;
    std::map<std::string, float> attributes;
    std::map<int, StatusEffect> effects;
    bool initialized = false;
    bool serverBlockBreaking = false;

    Dimension dimension() const;
    Vector3f feetPosition() const;
    bool hasEffect(int effectId) const;
};

}
