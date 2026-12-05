#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <cmath>
#include <string>

namespace solar {
namespace {

constexpr size_t kPositionWidth = 26;
constexpr size_t kFacingWidth = 14;
constexpr size_t kDimensionWidth = 12;
constexpr size_t kBiomeWidth = 24;

std::string field(char color, const std::string &value, size_t width) {
    const auto code = chat::code(color);
    return code + HudChannel::text(value, width - code.size());
}

std::string facing(float yaw) {
    static const char *const kNames[] = {"South +Z", "West -X", "North -Z", "East +X"};
    const double turned = std::fmod(std::fmod(static_cast<double>(yaw) + 45.0, 360.0) + 360.0, 360.0);
    return kNames[static_cast<int>(turned / 90.0) % 4];
}

class CoordinatesHud final : public Module {
public:
    CoordinatesHud()
        : Module({"coordinates_hud", "Coordinates", ModuleCategory::Visual,
                  "Shows your position, facing, dimension and biome on the HUD", false, {"coords"}}),
          positionX_(integer("pos_x", "Position X", 0, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", 0, 0, HudChannel::kGridRows - 1)) {
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Coordinates);
    }

    void onTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (!player.initialized) {
            context.automation().hud.hide(HudSection::Coordinates);
            return;
        }
        const auto feet = player.feetPosition();
        const auto block = [](float value) { return std::to_string(static_cast<long long>(std::floor(value))); };
        std::string section = "@c" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += field('f', block(feet.x) + " " + block(feet.y) + " " + block(feet.z), kPositionWidth);
        section += field('7', facing(player.yaw), kFacingWidth);
        section += field('7', std::string(toString(player.dimension())), kDimensionWidth);
        const auto biome = context.blocks().biomeAt(static_cast<int>(std::floor(feet.x)),
                                                    static_cast<int>(std::floor(feet.y)),
                                                    static_cast<int>(std::floor(feet.z)));
        section += field('a', biome ? biomeName(*biome) : std::string(), kBiomeWidth);
        context.automation().hud.set(HudSection::Coordinates, section);
    }

private:
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
};

SOLAR_MODULE(CoordinatesHud);

}
}
