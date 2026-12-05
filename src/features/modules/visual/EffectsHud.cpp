#include "solar/core/ChatStyle.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr size_t kIconWidth = 22;
constexpr size_t kNameWidth = 22;
constexpr size_t kTimeWidth = 8;
constexpr size_t kShown = 6;

std::string field(char color, const std::string &value, size_t width) {
    const auto code = chat::code(color);
    return code + HudChannel::text(value, width - code.size());
}

struct EffectInfo {
    const char *name;
    const char *icon;
    bool harmful;
};

const std::map<int, EffectInfo> &effects() {
    static const std::map<int, EffectInfo> kEffects = {
        {1, {"Speed", "speed_effect", false}},
        {2, {"Slowness", "slowness_effect", true}},
        {3, {"Haste", "haste_effect", false}},
        {4, {"Mining Fatigue", "mining_fatigue_effect", true}},
        {5, {"Strength", "strength_effect", false}},
        {8, {"Jump Boost", "jump_boost_effect", false}},
        {9, {"Nausea", "nausea_effect", true}},
        {10, {"Regeneration", "regeneration_effect", false}},
        {11, {"Resistance", "resistance_effect", false}},
        {12, {"Fire Resistance", "fire_resistance_effect", false}},
        {13, {"Water Breathing", "water_breathing_effect", false}},
        {14, {"Invisibility", "invisibility_effect", false}},
        {15, {"Blindness", "blindness_effect", true}},
        {16, {"Night Vision", "night_vision_effect", false}},
        {17, {"Hunger", "hunger_effect", true}},
        {18, {"Weakness", "weakness_effect", true}},
        {19, {"Poison", "poison_effect", true}},
        {20, {"Wither", "wither_effect", true}},
        {21, {"Health Boost", "health_boost_effect", false}},
        {22, {"Absorption", "absorption_effect", false}},
        {24, {"Levitation", "levitation_effect", true}},
        {25, {"Fatal Poison", "poison_effect", true}},
        {26, {"Conduit Power", "conduit_power_effect", false}},
        {27, {"Slow Falling", "slow_falling_effect", false}},
        {28, {"Bad Omen", "bad_omen_effect", true}},
        {29, {"Hero of the Village", "village_hero_effect", false}},
        {30, {"Darkness", "darkness_effect", true}},
        {31, {"Trial Omen", "trial_omen_effect", true}},
        {32, {"Wind Charged", "wind_charged_effect", true}},
        {33, {"Weaving", "weaving_effect", true}},
        {34, {"Oozing", "oozing_effect", true}},
        {35, {"Infested", "infested_effect", true}},
        {36, {"Raid Omen", "raid_omen_effect", true}},
    };
    return kEffects;
}

std::string level(int amplifier) {
    static const std::array<const char *, 10> kRoman = {"", " II", " III", " IV", " V",
                                                        " VI", " VII", " VIII", " IX", " X"};
    return amplifier >= 0 && amplifier < static_cast<int>(kRoman.size()) ? kRoman[amplifier]
                                                                           : " " + std::to_string(amplifier + 1);
}

std::string duration(int ticks) {
    const int seconds = ticks / 20;
    if (ticks < 0 || seconds >= 6000) {
        return "**:**";
    }
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%d:%02d", seconds / 60, seconds % 60);
    return buffer;
}

class EffectsHud final : public Module {
public:
    EffectsHud()
        : Module({"effects_hud", "EffectHUD", ModuleCategory::Visual,
                  "Shows your active potion effects and their time left on the HUD", false, {"effects"}}),
          positionX_(integer("pos_x", "Position X", HudChannel::kGridColumns - 1, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", 6, 0, HudChannel::kGridRows - 1)) {
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Effects);
    }

    void onTick(ModuleContext &context) override {
        std::vector<std::string> rows;
        for (const auto &[id, effect] : context.world().player().effects) {
            const auto found = effects().find(id);
            if (found == effects().end() || effect.durationTicks == 0 || rows.size() == kShown) {
                continue;
            }
            const auto &info = found->second;
            rows.push_back(HudChannel::text(info.icon, kIconWidth) +
                           field(info.harmful ? 'c' : 'f', info.name + level(effect.amplifier), kNameWidth) +
                           field('7', duration(effect.durationTicks), kTimeWidth));
        }
        auto &hud = context.automation().hud;
        if (rows.empty()) {
            hud.hide(HudSection::Effects);
            return;
        }
        std::string section = "@e" + HudChannel::cell(positionX_.value(), positionY_.value());
        for (size_t row = 0; row < kShown; ++row) {
            section += row < rows.size() ? rows[row]
                                         : std::string(kIconWidth, '~') + field('f', {}, kNameWidth) +
                                               field('7', {}, kTimeWidth);
        }
        hud.set(HudSection::Effects, section);
    }

private:
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
};

SOLAR_MODULE(EffectsHud);

}
}
