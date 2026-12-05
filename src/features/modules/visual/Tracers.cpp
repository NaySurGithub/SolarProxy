#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr double kCrosshairStep = 0.05;
constexpr double kCrosshairReach = 6.0;
constexpr double kCrosshairFallback = 0.2;
constexpr float kTargetHeight = 0.9f;
constexpr float kRenderDistance = 128.0f;
const uint32_t kColor = argb(30, 170, 255, 230);

Vector3f toVector(const CombatVec &value) {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
}

class Tracers final : public Module {
public:
    Tracers()
        : Module({"tracers", "Tracers", ModuleCategory::Visual, "Draws lines to nearby players."}),
          playersOnly_(toggle("players_only", "Players Only", true)) {
    }

    void onEnable(ModuleContext &context) override {
        const auto setting = chat::code('6') + tr(context, "View Bobbing") + chat::gray();
        context.message(chat::gray() +
                        trf(context, "Tip: Turn off {0} in video settings to have perfectly smooth tracers!", {setting}));
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto &world = context.world();
        const auto &self = world.player();
        const Vector3f start = crosshairOrigin(context);
        const Vector3f anchor{self.position.x, self.position.y - kPlayerEyeHeight, self.position.z};
        const bool attached = self.uniqueId != 0;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == self.runtimeId || isDead(entity) || isNonCombatant(entity.identifier) ||
                (playersOnly_.value() && !entity.isPlayer())) {
                continue;
            }
            const auto feet = entity.feetPosition();
            Vector3f from = start;
            Vector3f to{feet.x, feet.y + kTargetHeight, feet.z};
            if (attached) {
                from = {from.x - anchor.x, from.y - anchor.y, from.z - anchor.z};
                to = {to.x - anchor.x, to.y - anchor.y, to.z - anchor.z};
            }
            auto &line = canvas.line("tracer:" + std::to_string(runtimeId), from, to, kColor);
            line.maxRenderDistance = kRenderDistance;
            if (attached) {
                line.attachedTo = self.uniqueId;
            }
        }
    }

private:
    static Vector3f crosshairOrigin(ModuleContext &context) {
        const auto &player = context.world().player();
        const CombatVec eye = toCombatVec(player.position);
        const CombatVec direction = lookDirection(player.yaw, player.pitch);
        std::optional<std::array<int, 3>> last;
        for (double distance = kCrosshairStep; distance <= kCrosshairReach; distance += kCrosshairStep) {
            const CombatVec point = eye + direction * distance;
            const std::array<int, 3> block = {static_cast<int>(std::floor(point.x)),
                                              static_cast<int>(std::floor(point.y)),
                                              static_cast<int>(std::floor(point.z))};
            if (last && *last == block) {
                continue;
            }
            last = block;
            if (solidAt(context, point)) {
                return toVector(point);
            }
        }
        return toVector(eye + direction * kCrosshairFallback);
    }

    ToggleSetting &playersOnly_;
};

SOLAR_MODULE(Tracers);

}
}
