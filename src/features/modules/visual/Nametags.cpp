#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace solar {
namespace {

constexpr float kHeight = 2.15f;
constexpr float kRenderDistance = 128.0f;
const uint32_t kTextColor = argb(255, 255, 255);
const uint32_t kBackground = argb(0, 0, 0, 110);
const std::string kNamespace = "minecraft:";

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string displayName(const Entity &entity) {
    if (auto name = trimmed(entity.nameTag); !name.empty()) {
        return name;
    }
    std::string name = entity.identifier.rfind(kNamespace, 0) == 0 ? entity.identifier.substr(kNamespace.size())
                                                                   : entity.identifier;
    if (name.empty()) {
        return "Entity";
    }
    for (auto &character : name) {
        if (character == '_') {
            character = ' ';
        }
    }
    return name;
}

std::string displayHealth(const Entity &entity) {
    if (!entity.health || !entity.maxHealth || *entity.maxHealth <= 0.0f) {
        return {};
    }
    const bool whole = std::fmod(*entity.health, 1.0f) == 0.0f && std::fmod(*entity.maxHealth, 1.0f) == 0.0f;
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), whole ? "%.0f/%.0f HP" : "%.1f/%.1f HP", *entity.health,
                  *entity.maxHealth);
    return "\n" + chat::code('c') + buffer;
}

class Nametags final : public Module {
public:
    Nametags()
        : Module({"nametags", "Nametags", ModuleCategory::Visual, "Shows entity names and known health through walls.",
                  false, {"nametag"}}) {
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto &world = context.world();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == world.player().runtimeId || isDead(entity) || isNonCombatant(entity.identifier)) {
                continue;
            }
            auto &shape = canvas.text("nametag:" + std::to_string(runtimeId), {},
                                      displayName(entity) + displayHealth(entity), kTextColor);
            shape.maxRenderDistance = kRenderDistance;
            shape.background = kBackground;
            if (entity.uniqueId != 0) {
                shape.attachedTo = entity.uniqueId;
                shape.position = {0.0f, kHeight, 0.0f};
            } else {
                const auto feet = entity.feetPosition();
                shape.position = {feet.x, feet.y + kHeight, feet.z};
            }
        }
    }
};

SOLAR_MODULE(Nametags);

}
}
