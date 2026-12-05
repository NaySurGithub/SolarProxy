#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/World.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace solar {
namespace {

enum Category : int {
    Chest,
    DoubleChest,
    CopperChest,
    Barrel,
    Shulker,
    EnderChest,
    Hopper,
    Dispenser,
    Dropper,
    Crafter,
    Furnace,
    BlastFurnace,
    Smoker,
    BrewingStand,
    Shelf,
    ItemFrame,
    DecoratedPot,
    AmethystCluster,
    NetherPortal,
    MobHead,
    Sign,
    Spawner,
    Beacon,
    Piston,
    StickyPiston,
    CategoryCount,
    NoCategory = -1
};

struct CategoryInfo {
    const char *key;
    const char *label;
    uint8_t red;
    uint8_t green;
    uint8_t blue;
};

constexpr std::array<CategoryInfo, CategoryCount> kCategories = {{
    {"chest", "Chests", 255, 217, 25},
    {"double_chest", "Double Chests", 255, 217, 25},
    {"copper_chest", "Copper Chests", 204, 115, 51},
    {"barrel", "Barrels", 153, 102, 38},
    {"shulker", "Shulkers", 166, 51, 166},
    {"ender_chest", "Ender Chests", 25, 204, 191},
    {"hopper", "Hoppers", 102, 102, 102},
    {"dispenser", "Dispensers", 127, 127, 140},
    {"dropper", "Droppers", 127, 127, 140},
    {"crafter", "Crafters", 217, 140, 51},
    {"furnace", "Furnaces", 229, 76, 25},
    {"blast_furnace", "Blast Furnaces", 229, 76, 25},
    {"smoker", "Smokers", 229, 76, 25},
    {"brewing_stand", "Brewing Stands", 76, 178, 229},
    {"shelf", "Shelves", 178, 127, 76},
    {"item_frame", "Item Frames", 204, 204, 153},
    {"decorated_pot", "Decorated Pots", 191, 102, 63},
    {"amethyst_cluster", "Amethyst Clusters", 153, 76, 229},
    {"nether_portal", "Nether Portal", 140, 25, 217},
    {"mob_head", "Mob Heads", 229, 229, 229},
    {"sign", "Signs", 178, 140, 89},
    {"spawner", "Spawners", 25, 217, 229},
    {"beacon", "Beacons", 51, 242, 242},
    {"piston", "Pistons", 140, 178, 76},
    {"sticky_piston", "Sticky Pistons", 140, 178, 76},
}};

constexpr size_t kMaximumEntries = 200;
constexpr uint8_t kLineAlpha = 220;
constexpr uint8_t kEspAlpha = 127;
constexpr float kEspScale = 5.0f;
constexpr float kDoubleChestLift = 1.5f;
constexpr float kOriginDistance = 0.1f;
constexpr float kMaximumDistance = 128.0f;
constexpr int kChunkRadius = 8;
constexpr float kDegrees = 3.14159265358979323846f / 180.0f;
const std::string kEspText = "\xE2\x96\x88\xE2\x96\x88";
constexpr std::array<std::pair<int, int>, 4> kChestNeighbours = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

bool contains(const std::string &name, const char *part) {
    return name.find(part) != std::string::npos;
}

bool endsWith(const std::string &name, const std::string &suffix) {
    return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

int categoryFor(const std::string &name) {
    static const std::unordered_map<std::string, int> kExact = {
        {"minecraft:chest", Chest},
        {"minecraft:trapped_chest", Chest},
        {"minecraft:barrel", Barrel},
        {"minecraft:ender_chest", EnderChest},
        {"minecraft:hopper", Hopper},
        {"minecraft:dispenser", Dispenser},
        {"minecraft:dropper", Dropper},
        {"minecraft:crafter", Crafter},
        {"minecraft:furnace", Furnace},
        {"minecraft:lit_furnace", Furnace},
        {"minecraft:brewing_stand", BrewingStand},
        {"minecraft:chiseled_bookshelf", Shelf},
        {"minecraft:frame", ItemFrame},
        {"minecraft:glow_frame", ItemFrame},
        {"minecraft:decorated_pot", DecoratedPot},
        {"minecraft:portal", NetherPortal},
        {"minecraft:mob_spawner", Spawner},
        {"minecraft:beacon", Beacon},
    };
    const auto exact = kExact.find(name);
    if (exact != kExact.end()) {
        return exact->second;
    }
    if (contains(name, "copper_chest")) {
        return CopperChest;
    }
    if (contains(name, "shulker_box")) {
        return Shulker;
    }
    if (contains(name, "blast_furnace")) {
        return BlastFurnace;
    }
    if (contains(name, "smoker")) {
        return Smoker;
    }
    if (contains(name, "amethyst_cluster") || contains(name, "amethyst_bud")) {
        return AmethystCluster;
    }
    if (endsWith(name, "_skull") || endsWith(name, "_head")) {
        return MobHead;
    }
    if (contains(name, "sign")) {
        return Sign;
    }
    if (contains(name, "sticky_piston")) {
        return StickyPiston;
    }
    if (contains(name, "piston") && !contains(name, "piston_arm_collision")) {
        return Piston;
    }
    return NoCategory;
}

uint32_t colorOf(int category, uint8_t alpha) {
    const auto &info = kCategories[static_cast<size_t>(category)];
    return argb(info.red, info.green, info.blue, alpha);
}

Vector3f center(const BlockPos &position) {
    return {position.x + 0.5f, position.y + 0.5f, position.z + 0.5f};
}

std::string anchorKey(const BlockPos &position) {
    return std::to_string(position.x) + "," + std::to_string(position.y) + "," + std::to_string(position.z);
}

class BlockTracers final : public Module {
public:
    BlockTracers()
        : Module({"block_tracers", "BlockTracers", ModuleCategory::Visual, "Shows tracers and boxes on chosen blocks."}),
          showTracers_(toggle("tracers", "Show Tracers", true)), showEsp_(toggle("storage_esp", "Show ESP", true)) {
        for (size_t index = 0; index < kCategories.size(); ++index) {
            categories_[index] = &toggle(kCategories[index].key, kCategories[index].label, false);
        }
        setForm({}, false);
    }

    void onEnable(ModuleContext &context) override {
        columns_.clear();
        if (showTracers_.value()) {
            const auto setting = chat::code('6') + tr(context, "View Bobbing") + chat::gray();
            context.message(chat::gray() +
                            trf(context, "Tip: Turn off {0} in video settings to have perfectly smooth tracers!", {setting}));
        }
    }

    void onDisable(ModuleContext &) override {
        columns_.clear();
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        if (!showTracers_.value() && !showEsp_.value()) {
            return;
        }
        const auto &player = context.world().player();
        refresh(context.blocks(), player.position);
        auto tracked = visible(player.position);
        mergeDoubleChests(tracked);
        std::vector<std::pair<float, std::pair<BlockPos, int>>> candidates;
        for (const auto &[position, category] : tracked) {
            if (!categories_[static_cast<size_t>(category)]->value()) {
                continue;
            }
            const auto offset = center(position);
            const float dx = offset.x - player.position.x;
            const float dy = offset.y - player.position.y;
            const float dz = offset.z - player.position.z;
            candidates.push_back({dx * dx + dy * dy + dz * dz, {position, category}});
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
        if (candidates.size() > kMaximumEntries) {
            candidates.resize(kMaximumEntries);
        }
        const float yaw = player.yaw * kDegrees;
        const float pitch = player.pitch * kDegrees;
        const Vector3f direction{-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
        const Vector3f origin{player.position.x + direction.x * kOriginDistance,
                              player.position.y + direction.y * kOriginDistance,
                              player.position.z + direction.z * kOriginDistance};
        const Vector3f anchor{player.position.x, player.position.y - kPlayerEyeHeight, player.position.z};
        for (const auto &[distance, entry] : candidates) {
            const auto &[position, category] = entry;
            const auto key = anchorKey(position);
            if (showTracers_.value()) {
                const auto end = center(position);
                if (player.uniqueId != 0) {
                    auto &line = canvas.line("tracer:" + key,
                                             {origin.x - anchor.x, origin.y - anchor.y, origin.z - anchor.z},
                                             {end.x - anchor.x, end.y - anchor.y, end.z - anchor.z},
                                             colorOf(category, kLineAlpha));
                    line.attachedTo = player.uniqueId;
                } else {
                    canvas.line("tracer:" + key, origin, end, colorOf(category, kLineAlpha));
                }
            }
            if (!showEsp_.value()) {
                continue;
            }
            Vector3f location;
            if (!espLocation(position, category, tracked, location)) {
                continue;
            }
            auto &label = canvas.text("esp:" + key, location, kEspText, colorOf(category, kEspAlpha));
            label.scale = kEspScale;
        }
    }

private:
    struct Column {
        uint64_t revision = 0;
        std::vector<std::pair<BlockPos, int>> blocks;
    };

    void refresh(const BlockWorld &blocks, const Vector3f &position) {
        const int centerX = static_cast<int>(std::floor(position.x)) >> 4;
        const int centerZ = static_cast<int>(std::floor(position.z)) >> 4;
        for (auto column = columns_.begin(); column != columns_.end();) {
            const auto [chunkX, chunkZ] = column->first;
            const bool inRange = std::abs(chunkX - centerX) <= kChunkRadius && std::abs(chunkZ - centerZ) <= kChunkRadius;
            if (!inRange || blocks.columnRevision(chunkX, chunkZ) == 0) {
                column = columns_.erase(column);
            } else {
                ++column;
            }
        }
        std::unordered_map<const BlockState *, int> resolved;
        const auto classify = [&resolved](const BlockState &state) {
            const auto found = resolved.find(&state);
            if (found != resolved.end()) {
                return found->second;
            }
            const int category = categoryFor(state.name);
            resolved.emplace(&state, category);
            return category;
        };
        for (int chunkX = centerX - kChunkRadius; chunkX <= centerX + kChunkRadius; ++chunkX) {
            for (int chunkZ = centerZ - kChunkRadius; chunkZ <= centerZ + kChunkRadius; ++chunkZ) {
                const auto revision = blocks.columnRevision(chunkX, chunkZ);
                if (revision == 0) {
                    continue;
                }
                auto &column = columns_[{chunkX, chunkZ}];
                if (column.revision == revision) {
                    continue;
                }
                column.revision = revision;
                column.blocks.clear();
                const auto found = blocks.findInColumn(chunkX, chunkZ, [&classify](const BlockState &state) {
                    return classify(state) != NoCategory;
                });
                for (const auto &block : found) {
                    const auto lookup = blocks.blockAt(block.x, block.y, block.z);
                    if (lookup.found()) {
                        column.blocks.push_back({block, classify(*lookup.state)});
                    }
                }
            }
        }
    }

    std::map<BlockPos, int> visible(const Vector3f &position) const {
        std::map<BlockPos, int> result;
        const float limit = kMaximumDistance * kMaximumDistance;
        for (const auto &[key, column] : columns_) {
            for (const auto &[block, category] : column.blocks) {
                const auto offset = center(block);
                const float dx = offset.x - position.x;
                const float dy = offset.y - position.y;
                const float dz = offset.z - position.z;
                if (dx * dx + dy * dy + dz * dz <= limit) {
                    result.emplace(block, category);
                }
            }
        }
        return result;
    }

    static void mergeDoubleChests(std::map<BlockPos, int> &positions) {
        for (auto &[position, category] : positions) {
            if (category != Chest) {
                continue;
            }
            for (const auto &[dx, dz] : kChestNeighbours) {
                const auto neighbour = positions.find({position.x + dx, position.y, position.z + dz});
                if (neighbour != positions.end() && neighbour->second == Chest) {
                    category = DoubleChest;
                    neighbour->second = DoubleChest;
                    break;
                }
            }
        }
    }

    static bool espLocation(const BlockPos &position, int category, const std::map<BlockPos, int> &tracked,
                            Vector3f &location) {
        if (category == DoubleChest) {
            for (const auto &[dx, dz] : kChestNeighbours) {
                const BlockPos partner{position.x + dx, position.y, position.z + dz};
                const auto found = tracked.find(partner);
                if (found == tracked.end() || found->second != DoubleChest) {
                    continue;
                }
                const bool canonical = position.x != partner.x ? position.x < partner.x : position.z < partner.z;
                if (!canonical) {
                    return false;
                }
                location = {(position.x + partner.x) * 0.5f + 0.5f, position.y + kDoubleChestLift,
                            (position.z + partner.z) * 0.5f + 0.5f};
                return true;
            }
        }
        location = center(position);
        return true;
    }

    ToggleSetting &showTracers_;
    ToggleSetting &showEsp_;
    std::array<ToggleSetting *, CategoryCount> categories_{};
    std::map<std::pair<int, int>, Column> columns_;
};

SOLAR_MODULE(BlockTracers);

}
}
