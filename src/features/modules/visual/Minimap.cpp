#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr int kSide = HudChannel::kMinimapSide;
constexpr int kScanAbove = 24;
constexpr int kScanBelow = 48;
constexpr int kRefreshTicks = 10;

bool contains(const std::string &name, const char *part) {
    return name.find(part) != std::string::npos;
}

bool transparent(const std::string &name) {
    static const char *const kParts[] = {
        "minecraft:air", "short_grass", "tall_grass", "fern", "flower", "sapling", "torch", "rail", "button",
        "pressure_plate", "sign", "banner", "vine", "dead_bush", "poppy", "dandelion", "tulip", "orchid", "allium",
        "bluet", "daisy", "cornflower", "lily_of_the_valley", "wither_rose", "double_plant", "glow_lichen", "web",
        "barrier", "light_block", "structure_void", "lever", "tripwire", "redstone_wire", "carpet", "lantern",
        "pink_petals", "leaf_litter", "bush", "sweet_berry", "seagrass", "kelp", "sugar_cane"};
    return std::any_of(std::begin(kParts), std::end(kParts), [&](const char *part) { return contains(name, part); });
}

enum MapColor : char {
    kWater, kLava, kFoliage, kSnow, kGrass, kSand, kTerracotta, kDirt, kWood, kNether, kStone, kDark, kUnknown,
    kColors
};
constexpr int kShaded = kColors;

MapColor colorOf(const std::string &name) {
    struct Rule {
        const char *part;
        MapColor color;
    };
    static const Rule kRules[] = {
        {"water", kWater},          {"lava", kLava},           {"leaves", kFoliage},     {"snow", kSnow},
        {"ice", kSnow},             {"grass_block", kGrass},   {"moss", kGrass},         {"mycelium", kTerracotta},
        {"red_sand", kTerracotta},  {"terracotta", kTerracotta}, {"sand", kSand},        {"end_stone", kSand},
        {"dirt", kDirt},            {"podzol", kDirt},         {"mud", kDirt},           {"farmland", kDirt},
        {"grass_path", kDirt},      {"log", kWood},            {"wood", kWood},          {"planks", kWood},
        {"stem", kWood},            {"hyphae", kWood},         {"netherrack", kNether},  {"crimson", kNether},
        {"warped", kNether},        {"nether", kNether},       {"deepslate", kDark},     {"obsidian", kDark},
        {"blackstone", kDark},      {"basalt", kDark},         {"bedrock", kDark},
    };
    for (const auto &rule : kRules) {
        if (contains(name, rule.part)) {
            return rule.color;
        }
    }
    return kStone;
}

char letter(MapColor color, bool shaded) {
    return static_cast<char>('a' + color + (shaded ? kShaded : 0));
}

char facingLetter(float yaw) {
    const double bearing = std::fmod(std::fmod(static_cast<double>(yaw) + 180.0, 360.0) + 360.0, 360.0);
    return static_cast<char>('a' + static_cast<int>(std::lround(bearing / 45.0)) % 8);
}

struct Surface {
    MapColor color = kUnknown;
    int height = 0;
};

class Minimap final : public Module {
public:
    Minimap()
        : Module({"minimap", "Minimap", ModuleCategory::Visual,
                  "Shows a north-up map of the blocks around you on the HUD", false, {"map"}}),
          positionX_(integer("pos_x", "Position X", HudChannel::kGridColumns - 1, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", 0, 0, HudChannel::kGridRows - 1)),
          scale_(integer("scale", "Blocks per Pixel", 1, 1, 4)) {
    }

    void onEnable(ModuleContext &) override {
        sinceRefresh_ = kRefreshTicks;
        center_.reset();
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Minimap);
    }

    void onTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (!player.initialized) {
            context.automation().hud.hide(HudSection::Minimap);
            return;
        }
        const auto feet = player.feetPosition();
        const std::array<int, 3> center = {static_cast<int>(std::floor(feet.x)), static_cast<int>(std::floor(feet.y)),
                                           static_cast<int>(std::floor(feet.z))};
        if (center_ != center || ++sinceRefresh_ >= kRefreshTicks) {
            center_ = center;
            sinceRefresh_ = 0;
            pixels_ = draw(context, center);
        }
        std::string section = "@m" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += facingLetter(player.yaw);
        section += pixels_;
        context.automation().hud.set(HudSection::Minimap, section);
    }

private:
    Surface surface(const BlockWorld &blocks, int x, int z, int top, int bottom) const {
        for (int y = top; y >= bottom; --y) {
            const auto block = blocks.blockAt(x, y, z);
            if (block.result == BlockLookupResult::NotLoaded) {
                return {};
            }
            if (block.state == nullptr || transparent(block.state->name)) {
                continue;
            }
            return {colorOf(block.state->name), y};
        }
        return {};
    }

    std::string draw(ModuleContext &context, const std::array<int, 3> &center) const {
        const auto &blocks = context.blocks();
        const auto range = blocks.heightRange(blocks.dimension());
        const int top = std::min(center[1] + kScanAbove, range.maximumY());
        const int bottom = std::max(center[1] - kScanBelow, range.minimumY());
        const int scale = scale_.value();
        std::string pixels;
        pixels.reserve(kSide * kSide);
        std::array<std::optional<int>, kSide> north{};
        for (int row = -1; row < kSide; ++row) {
            for (int column = 0; column < kSide; ++column) {
                const int x = center[0] + (column - kSide / 2) * scale;
                const int z = center[2] + (row - kSide / 2) * scale;
                const auto found = surface(blocks, x, z, top, bottom);
                const std::optional<int> height =
                    found.color == kUnknown ? std::nullopt : std::optional<int>(found.height);
                if (row >= 0) {
                    const bool shaded = height && north[column] && *height < *north[column];
                    pixels += letter(found.color, shaded);
                }
                north[column] = height;
            }
        }
        return pixels;
    }

    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    IntegerSetting &scale_;
    std::optional<std::array<int, 3>> center_;
    int sinceRefresh_ = 0;
    std::string pixels_;
};

SOLAR_MODULE(Minimap);

}
}
