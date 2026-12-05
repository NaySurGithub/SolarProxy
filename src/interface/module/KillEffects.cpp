#include "solar/interface/module/KillEffects.h"

#include <set>

namespace solar {

using std::chrono::milliseconds;

const std::vector<KillEffectDefinition> &killEffects() {
    static const std::vector<KillEffectDefinition> effects{
        {"suns", "Suns", {{"solar:kill_suns", milliseconds(1700)}},
         {{"firework.large_blast", 1.0f, 1.3f}, {"random.levelup", 0.6f, 1.6f}}},
        {"supernova", "Supernova", {{"solar:kill_supernova", milliseconds(1800)}},
         {{"beacon.activate", 1.0f, 1.8f}, {"random.explode", 0.8f, 0.7f}}},
        {"soul", "Soul", {{"solar:kill_soul", milliseconds(2200)}},
         {{"mob.allay.idle", 1.0f, 0.8f}, {"random.orb", 0.5f, 0.6f}}},
        {"blackhole", "Black Hole", {{"solar:kill_blackhole", milliseconds(2000)}},
         {{"portal.travel", 0.35f, 2.0f}, {"mob.endermen.portal", 1.0f, 0.5f}}, milliseconds(1100)},
        {"meteor", "Meteor", {{"solar:kill_meteor", milliseconds(2000)}},
         {{"mob.ghast.fireball", 1.0f, 0.6f}, {"random.explode", 1.0f, 0.8f}}},
        {"gg", "GG", {{"solar:kill_gg", milliseconds(2000)}},
         {{"random.levelup", 1.0f, 1.2f}, {"note.pling", 0.8f, 2.0f}}},
        {"lightning", "Lightning", {{"minecraft:lightning_bolt", milliseconds(1000)}},
         {{"ambient.weather.thunder", 1.0f, 1.0f}, {"random.explode", 0.6f, 1.0f}}},
    };
    return effects;
}

std::vector<std::string> killEffectEntities() {
    std::set<std::string> identifiers;
    for (const auto &effect : killEffects()) {
        for (const auto &spawn : effect.spawns) {
            if (spawn.identifier.rfind("solar:", 0) == 0) identifiers.insert(spawn.identifier);
        }
    }
    return {identifiers.begin(), identifiers.end()};
}

}
