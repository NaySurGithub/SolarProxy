#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/HudChannel.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

constexpr double kPi = 3.14159265358979;
constexpr int kPositions = 24;
constexpr int kSimulationSteps = 100;
constexpr double kMovingSpeed = 0.05;
constexpr double kHalfFovY = 35.0 * kPi / 180.0;
constexpr double kAspect = 16.0 / 9.0;

struct Kind {
    char color;
    const char *item;
    double gravity;
    double drag;
    bool arrowLike;
};

const std::unordered_map<std::string, uint32_t> kGlyphs = {
    {"minecraft:arrow", 0xF285},       {"minecraft:ender_pearl", 0xF32E}, {"minecraft:splash_potion", 0xF3DB},
    {"minecraft:egg", 0xF328},         {"minecraft:snowball", 0xF418},    {"minecraft:fire_charge", 0xF335}};

void appendUtf8(std::string &out, uint32_t codePoint) {
    out += static_cast<char>(0xE0 | (codePoint >> 12));
    out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (codePoint & 0x3F));
}

class Indicators final : public Module {
public:
    Indicators()
        : Module({"indicators", "Indicators", ModuleCategory::Visual,
                  "Draws arrows on screen when projectiles are nearby or hitting you.", false, {}}),
          alertType_(choice("alert_type", "Alert Type", {"Always", "Threat", "Hit Only"}, "Threat")),
          showArrows_(toggle("show_arrows", "Show Arrows", true)),
          showPearls_(toggle("show_pearls", "Show Pearls", false)),
          showPotions_(toggle("show_potions", "Show Potions", false)),
          showEggs_(toggle("show_eggs", "Show Eggs", true)),
          showSnowballs_(toggle("show_snowballs", "Show Snowballs", true)),
          showFireballs_(toggle("show_fireballs", "Show Fireballs", true)),
          showDistance_(toggle("show_distance", "Show Distance", false)) {
        showDistance_.setHint("Renders the distance next to the arrow");
        setArrayInfo({"alert_type"});
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Indicators);
        last_.clear();
    }

    void onTick(ModuleContext &context) override {
        const auto &world = context.world();
        const auto &self = world.player();
        if (!self.initialized) {
            context.automation().hud.hide(HudSection::Indicators);
            return;
        }
        const CombatVec eye = toCombatVec(self.position);
        const CombatVec forward = lookDirection(self.yaw, self.pitch);
        const CombatVec right = normalized(cross(forward, {0.0, 1.0, 0.0}));
        const CombatVec up = cross(right, forward);

        struct Shown {
            double distance;
            int position;
            char color;
            bool hit;
            int fade;
            std::string item;
        };
        std::vector<Shown> shown;
        std::unordered_map<uint64_t, CombatVec> seen;
        for (const auto &[runtimeId, entity] : world.entities()) {
            const auto kind = kindOf(entity.identifier);
            if (!kind) continue;
            CombatVec position{entity.position.x, entity.position.y, entity.position.z};
            seen[runtimeId] = position;
            CombatVec velocity{entity.velocity.x, entity.velocity.y, entity.velocity.z};
            if (const auto last = last_.find(runtimeId); last != last_.end()) {
                const CombatVec moved = position - last->second;
                if (moved.x != 0.0 || moved.y != 0.0 || moved.z != 0.0) velocity = moved;
            }
            if (length(velocity) < kMovingSpeed) continue;

            const auto [closest, struck] = simulate(context, *kind, position, velocity);
            bool hit = kind->arrowLike ? closest < 3.0 : struck;
            const double threat = kind->arrowLike ? 12.0 : 5.0;
            if (alertType_.value() == "Hit Only") {
                if (!struck) continue;
                hit = true;
            } else if (alertType_.value() == "Threat" && closest > threat && !struck) {
                continue;
            }

            const CombatVec offset = position - eye;
            const double x = dot(offset, right), y = dot(offset, up), z = dot(offset, forward);
            const double tanY = std::tan(kHalfFovY);
            if (z > 0.0 && std::fabs(y / z) < tanY && std::fabs(x / z) < tanY * kAspect) continue;
            double angle = std::atan2(x, y);
            if (angle < 0.0) angle += 2.0 * kPi;
            const int slot = static_cast<int>(std::lround(angle / (2.0 * kPi) * kPositions)) % kPositions;
            const int fade = !hit && alertType_.value() == "Threat" ? std::min(200, static_cast<int>(length(offset) * 2.0)) : 0;
            shown.push_back({length(offset), slot, kind->color, hit, fade, kind->item});
        }
        last_ = std::move(seen);

        std::sort(shown.begin(), shown.end(), [](const Shown &a, const Shown &b) { return a.distance < b.distance; });
        std::string section = "@j";
        for (size_t slot = 0; slot < HudChannel::kIndicatorSlots; ++slot) {
            if (slot >= shown.size()) {
                section += std::string(HudChannel::kIndicatorSlotSize, '~');
                continue;
            }
            const auto &one = shown[slot];
            section += static_cast<char>('A' + one.position);
            section += one.color;
            section += one.hit ? 'h' : static_cast<char>('a' + (one.fade + 25) / 50);
            appendUtf8(section, kGlyphs.at(one.item));
            std::string distance = showDistance_.value() && one.fade < 200 ? std::to_string(std::min(999, static_cast<int>(one.distance))) : "";
            distance.resize(3, '~');
            section += distance;
        }
        context.automation().hud.set(HudSection::Indicators, section);
    }

private:
    const Kind *kindOf(const std::string &identifier) const {
        static const Kind kArrow{'o', "minecraft:arrow", 0.05, 0.99, true};
        static const Kind kPearl{'p', "minecraft:ender_pearl", 0.03, 0.99, false};
        static const Kind kPotion{'m', "minecraft:splash_potion", 0.05, 0.99, false};
        static const Kind kEgg{'e', "minecraft:egg", 0.03, 0.99, false};
        static const Kind kSnowball{'s', "minecraft:snowball", 0.03, 0.99, false};
        static const Kind kFireball{'r', "minecraft:fire_charge", 0.0, 1.0, true};
        if (identifier == "minecraft:arrow") return showArrows_.value() ? &kArrow : nullptr;
        if (identifier == "minecraft:ender_pearl") return showPearls_.value() ? &kPearl : nullptr;
        if (identifier == "minecraft:splash_potion" || identifier == "minecraft:lingering_potion") {
            return showPotions_.value() ? &kPotion : nullptr;
        }
        if (identifier == "minecraft:egg") return showEggs_.value() ? &kEgg : nullptr;
        if (identifier == "minecraft:snowball") return showSnowballs_.value() ? &kSnowball : nullptr;
        if (identifier == "minecraft:fireball" || identifier == "minecraft:small_fireball") {
            return showFireballs_.value() ? &kFireball : nullptr;
        }
        return nullptr;
    }

    static std::pair<double, bool> simulate(ModuleContext &context, const Kind &kind, CombatVec position,
                                            CombatVec velocity) {
        const auto feet = context.world().player().feetPosition();
        const CombatVec base{feet.x, feet.y, feet.z};
        double closest = 1000.0;
        for (int step = 0; step < kSimulationSteps; ++step) {
            position = position + velocity;
            velocity = {velocity.x * kind.drag, velocity.y * kind.drag - kind.gravity, velocity.z * kind.drag};
            closest = std::min(closest, length(position - base));
            if (position.x > base.x - 0.6 && position.x < base.x + 0.6 && position.z > base.z - 0.6 &&
                position.z < base.z + 0.6 && position.y > base.y - 0.3 && position.y < base.y + 2.1) {
                return {0.0, true};
            }
            if (solidAt(context, position) || position.y < -128.0) break;
        }
        return {closest, false};
    }

    static double dot(const CombatVec &a, const CombatVec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static double length(const CombatVec &v) { return std::sqrt(dot(v, v)); }
    static CombatVec cross(const CombatVec &a, const CombatVec &b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }
    static CombatVec normalized(const CombatVec &v) {
        const double l = length(v);
        return l > 1e-9 ? CombatVec{v.x / l, v.y / l, v.z / l} : CombatVec{1.0, 0.0, 0.0};
    }

    ChoiceSetting &alertType_;
    ToggleSetting &showArrows_;
    ToggleSetting &showPearls_;
    ToggleSetting &showPotions_;
    ToggleSetting &showEggs_;
    ToggleSetting &showSnowballs_;
    ToggleSetting &showFireballs_;
    ToggleSetting &showDistance_;
    std::unordered_map<uint64_t, CombatVec> last_;
};

SOLAR_MODULE(Indicators);

}
}
