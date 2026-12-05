#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/MovementConstants.h"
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

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

class ThirdPersonNametag final : public Module {
public:
    ThirdPersonNametag()
        : Module({"third_person_nametag", "ThirdPersonNametag", ModuleCategory::Visual,
                  "Shows your own nametag above your head so you can read it in third person.", false,
                  {"tpnametag"}}),
          serverTag_(toggle("server_nametag", "Server Nametag", true)),
          showHealth_(toggle("show_health", "Show Health", true)) {
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        if (moduleEnabled(context, "free_cam")) {
            return;
        }
        const auto &player = context.world().player();
        std::string name;
        if (serverTag_.value()) {
            name = trimmed(player.serverNameTag);
        }
        if (name.empty() && moduleEnabled(context, "nickname")) {
            name = trimmed(moduleSetting(context, "nickname", "value").value_or(""));
        }
        if (name.empty()) {
            name = trimmed(player.name);
        }
        if (name.empty()) {
            return;
        }
        Vector3f position{0.0f, kHeight, 0.0f};
        if (player.uniqueId == 0) {
            position = {player.position.x, player.position.y - kPlayerEyeHeight + kHeight, player.position.z};
        }
        auto &shape = canvas.text("third_person_nametag", position, name + health(player), kTextColor);
        shape.maxRenderDistance = kRenderDistance;
        shape.background = kBackground;
        if (player.uniqueId != 0) {
            shape.attachedTo = player.uniqueId;
        }
    }

private:
    std::string health(const PlayerState &player) const {
        if (!showHealth_.value() || player.maxHealth <= 0.0f) {
            return {};
        }
        const bool whole = std::fmod(player.health, 1.0f) == 0.0f && std::fmod(player.maxHealth, 1.0f) == 0.0f;
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), whole ? "%.0f/%.0f HP" : "%.1f/%.1f HP", player.health,
                      player.maxHealth);
        return "\n" + chat::code('c') + buffer;
    }

    ToggleSetting &serverTag_;
    ToggleSetting &showHealth_;
};

SOLAR_MODULE(ThirdPersonNametag);

}
}
