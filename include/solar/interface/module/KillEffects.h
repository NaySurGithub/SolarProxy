#pragma once

#include <chrono>
#include <string>
#include <vector>

namespace solar {

struct KillEffectSpawn {
    std::string identifier;
    std::chrono::milliseconds lifetime;
};

struct KillEffectSound {
    std::string name;
    float volume = 1.0f;
    float pitch = 1.0f;
};

struct KillEffectDefinition {
    std::string id;
    std::string name;
    std::vector<KillEffectSpawn> spawns;
    std::vector<KillEffectSound> sounds;
    std::chrono::milliseconds consumeVictim{0};
};

const std::vector<KillEffectDefinition> &killEffects();

std::vector<std::string> killEffectEntities();

}
