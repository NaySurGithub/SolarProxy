#include "solar/core/ChatStyle.h"
#include "solar/game/render/ChunkHighlight.h"
#include "solar/game/world/BlockLight.h"
#include "solar/game/world/BlockPalette.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlaySoundPacket.h"
#include "solar/interface/module/Notifications.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
using ChunkKey = std::pair<int, int>;

enum Signal : uint8_t {
    SignalNone,
    SignalTrial,
    SignalDeepslate,
    SignalCobbledDeepslate,
    SignalRotatedDeepslate,
    SignalEndStone,
    SignalCobblestone,
    SignalDeepslateBricks,
    SignalObsidian,
    SignalOre,
    SignalDiamond,
    SignalPiston,
    SignalStairs,
    SignalHopper,
    SignalChest,
    SignalWorkstation,
    SignalFurnace,
    SignalBee,
    SignalVine,
    SignalSeagrass,
    SignalFlower,
    SignalRepeater,
    SignalPoweredRepeater,
    SignalBuddingAmethyst,
    SignalAmethyst,
    SignalCalcite
};

constexpr int kEndDimension = 2;
constexpr int kScanTop = 128;
constexpr int kAirTop = 60;
constexpr int kTrialThreshold = 50;
constexpr int kMagicSpotThreshold = 10;
constexpr int kMagicSpotRadius = 11;
constexpr int kGeodeMinimumY = -64;
constexpr int kGeodeMaximumY = 48;
constexpr int kLongRunLimit = 50;
constexpr int kLongRunDeepLimit = 20;
constexpr int kLongRunDeepY = -8;
constexpr size_t kLongRunTrackLimit = 99;
constexpr std::chrono::seconds kNotifyCooldown{45};
constexpr std::chrono::seconds kAlertWindow{60};
constexpr size_t kAlertLimit = 4;
constexpr std::chrono::seconds kCleanupInterval{30};
constexpr std::chrono::seconds kEntityScanInterval{1};
constexpr size_t kChunksPerTick = 4;
constexpr int kLightAreaRadius = 2;
constexpr int kLightAreaWidth = 2 * kLightAreaRadius + 1;
const std::string kAir = "minecraft:air";
const std::string kCaveAir = "minecraft:cave_air";
const std::string kVoidAir = "minecraft:void_air";
const std::string kDeepslate = "minecraft:deepslate";
const std::string kAmethystCluster = "minecraft:amethyst_cluster";
const double kGeodeCount = 0x1.4000000000000p+5;
const double kGeodeCountStep = 0x1.c71c71c71c71cp+1;
const double kGeodeCalcite = 0x1.e000000000000p+3;
const double kGeodeCalciteStep = 0x1.5555555555555p+0;
const double kGeodeDensity = 0x1.eb851eb851eb8p-7;
const double kGeodeDensityStep = 0x1.5d867bac342b2p-10;
const double kGeodeSpread = 0x1.8000000000000p+2;
const double kGeodeSpreadStep = 0x1.c71c72268e094p-2;
const double kGeodeAir = 0x1.47ae147ae147bp-4;
const double kGeodeAirStep = 0x1.ba5e353f7ced9p-6;

const std::array<BlockPos, 6> kNeighbourOffsets = {{{0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 0, 1}}};
const std::array<BlockPos, 6> kExposureOffsets = {{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
const std::array<std::array<BlockPos, 2>, 3> kRunAxes = {
    {{{{1, 0, 0}, {-1, 0, 0}}}, {{{0, 0, 1}, {0, 0, -1}}}, {{{0, 1, 0}, {0, -1, 0}}}}};
const std::array<ChunkKey, 16> kDependencyOffsets = {{{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-2, 0}, {2, 0}, {0, -2}, {0, 2},
                                                      {-3, 0}, {3, 0}, {0, -3}, {0, 3}, {-4, 0}, {4, 0}, {0, -4}, {0, 4}}};
const std::set<std::string> kHiddenOreCover = {"minecraft:netherrack", "minecraft:cobblestone",
                                               "minecraft:cobbled_deepslate", "minecraft:stone",
                                               "minecraft:obsidian", "minecraft:deepslate"};

const std::unordered_map<std::string, Signal> &classification() {
    static const std::unordered_map<std::string, Signal> table = {
        {"minecraft:tuff_bricks", SignalTrial},
        {"minecraft:waxed_copper", SignalTrial},
        {"minecraft:waxed_oxidized_copper", SignalTrial},
        {"minecraft:cobbled_deepslate", SignalCobbledDeepslate},
        {"minecraft:end_stone", SignalEndStone},
        {"minecraft:cobblestone", SignalCobblestone},
        {"minecraft:mossy_cobblestone", SignalCobblestone},
        {"minecraft:deepslate_tiles", SignalDeepslateBricks},
        {"minecraft:deepslate_bricks", SignalDeepslateBricks},
        {"minecraft:chiseled_deepslate", SignalDeepslateBricks},
        {"minecraft:polished_deepslate", SignalDeepslateBricks},
        {"minecraft:obsidian", SignalObsidian},
        {"minecraft:coal_ore", SignalOre},
        {"minecraft:gold_ore", SignalOre},
        {"minecraft:iron_ore", SignalOre},
        {"minecraft:lapis_ore", SignalOre},
        {"minecraft:copper_ore", SignalOre},
        {"minecraft:emerald_ore", SignalOre},
        {"minecraft:redstone_ore", SignalOre},
        {"minecraft:deepslate_coal_ore", SignalOre},
        {"minecraft:deepslate_gold_ore", SignalOre},
        {"minecraft:deepslate_iron_ore", SignalOre},
        {"minecraft:deepslate_lapis_ore", SignalOre},
        {"minecraft:deepslate_copper_ore", SignalOre},
        {"minecraft:deepslate_emerald_ore", SignalOre},
        {"minecraft:deepslate_redstone_ore", SignalOre},
        {"minecraft:diamond_ore", SignalDiamond},
        {"minecraft:deepslate_diamond_ore", SignalDiamond},
        {"minecraft:ancient_debris", SignalDiamond},
        {"minecraft:piston", SignalPiston},
        {"minecraft:sticky_piston", SignalPiston},
        {"minecraft:moving_block", SignalPiston},
        {"minecraft:piston_arm_collision", SignalPiston},
        {"minecraft:sticky_piston_arm_collision", SignalPiston},
        {"minecraft:oak_stairs", SignalStairs},
        {"minecraft:stone_stairs", SignalStairs},
        {"minecraft:spruce_stairs", SignalStairs},
        {"minecraft:dark_oak_stairs", SignalStairs},
        {"minecraft:cobblestone_stairs", SignalStairs},
        {"minecraft:deepslate_brick_stairs", SignalStairs},
        {"minecraft:cobbled_deepslate_stairs", SignalStairs},
        {"minecraft:polished_deepslate_stairs", SignalStairs},
        {"minecraft:hopper", SignalHopper},
        {"minecraft:chest", SignalChest},
        {"minecraft:trapped_chest", SignalChest},
        {"minecraft:anvil", SignalWorkstation},
        {"minecraft:chipped_anvil", SignalWorkstation},
        {"minecraft:damaged_anvil", SignalWorkstation},
        {"minecraft:crafting_table", SignalWorkstation},
        {"minecraft:barrel", SignalFurnace},
        {"minecraft:smoker", SignalFurnace},
        {"minecraft:furnace", SignalFurnace},
        {"minecraft:lit_smoker", SignalFurnace},
        {"minecraft:lit_furnace", SignalFurnace},
        {"minecraft:ender_chest", SignalFurnace},
        {"minecraft:blast_furnace", SignalFurnace},
        {"minecraft:lit_blast_furnace", SignalFurnace},
        {"minecraft:enchanting_table", SignalFurnace},
        {"minecraft:beehive", SignalBee},
        {"minecraft:bee_nest", SignalBee},
        {"minecraft:vine", SignalVine},
        {"minecraft:seagrass", SignalSeagrass},
        {"minecraft:tall_seagrass", SignalSeagrass},
        {"minecraft:lilac", SignalFlower},
        {"minecraft:peony", SignalFlower},
        {"minecraft:poppy", SignalFlower},
        {"minecraft:allium", SignalFlower},
        {"minecraft:dandelion", SignalFlower},
        {"minecraft:red_tulip", SignalFlower},
        {"minecraft:rose_bush", SignalFlower},
        {"minecraft:sunflower", SignalFlower},
        {"minecraft:cornflower", SignalFlower},
        {"minecraft:pink_tulip", SignalFlower},
        {"minecraft:azure_bluet", SignalFlower},
        {"minecraft:blue_orchid", SignalFlower},
        {"minecraft:oxeye_daisy", SignalFlower},
        {"minecraft:pink_petals", SignalFlower},
        {"minecraft:torchflower", SignalFlower},
        {"minecraft:white_tulip", SignalFlower},
        {"minecraft:wildflowers", SignalFlower},
        {"minecraft:wither_rose", SignalFlower},
        {"minecraft:orange_tulip", SignalFlower},
        {"minecraft:cactus_flower", SignalFlower},
        {"minecraft:cherry_leaves", SignalFlower},
        {"minecraft:chorus_flower", SignalFlower},
        {"minecraft:spore_blossom", SignalFlower},
        {"minecraft:pitcher_plant", SignalFlower},
        {"minecraft:open_eyeblossom", SignalFlower},
        {"minecraft:flowering_azalea", SignalFlower},
        {"minecraft:closed_eyeblossom", SignalFlower},
        {"minecraft:lily_of_the_valley", SignalFlower},
        {"minecraft:mangrove_propagule", SignalFlower},
        {"minecraft:azalea_leaves_flowered", SignalFlower},
        {"minecraft:unpowered_repeater", SignalRepeater},
        {"minecraft:powered_repeater", SignalPoweredRepeater},
        {"minecraft:budding_amethyst", SignalBuddingAmethyst},
        {"minecraft:amethyst_block", SignalAmethyst},
        {"minecraft:amethyst_cluster", SignalAmethyst},
        {"minecraft:large_amethyst_bud", SignalAmethyst},
        {"minecraft:medium_amethyst_bud", SignalAmethyst},
        {"minecraft:small_amethyst_bud", SignalAmethyst},
        {"minecraft:calcite", SignalCalcite},
        {"minecraft:smooth_basalt", SignalCalcite},
    };
    return table;
}

Signal classify(const std::string &name) {
    const auto found = classification().find(name);
    return found == classification().end() ? SignalNone : found->second;
}

bool airName(const std::string &name) {
    return name.empty() || name == kAir;
}

bool liquidName(const std::string &name) {
    return name == "minecraft:water" || name == "minecraft:flowing_water" || name == "minecraft:lava" ||
           name == "minecraft:flowing_lava";
}

BlockPos add(const BlockPos &position, const BlockPos &offset, int scale = 1) {
    return {position.x + offset.x * scale, position.y + offset.y * scale, position.z + offset.z * scale};
}

struct Settings {
    bool deepslate = false;
    bool cobbledDeepslate = true;
    bool rotatedDeepslate = true;
    bool endStone = false;
    bool ignoreExposed = true;
    bool ignoreTrialChambers = true;
    bool smartBase = true;
    int blockSensitivity = 5;
    int smartSensitivity = 15;
    bool amethyst = true;
    int amethystSensitivity = 5;
};

struct EntitySignals {
    int mobs = 0;
    int droppedItems = 0;
    int polarBears = 0;

    bool operator==(const EntitySignals &other) const {
        return mobs == other.mobs && droppedItems == other.droppedItems && polarBears == other.polarBears;
    }
};

struct Evidence {
    EntitySignals entities;
    std::map<BlockPos, uint8_t> deepslateRuns;
    std::map<std::pair<int, int>, std::vector<int>> oreColumns;
    std::vector<BlockPos> ores;
    std::vector<BlockPos> diamonds;
    std::vector<BlockPos> amethyst;
    std::vector<BlockPos> workstations;
    int deepslateBricks = 0;
    int obsidian = 0;
    int pistons = 0;
    int stairs = 0;
    int storage = 0;
    int chests = 0;
    int bees = 0;
    int shallowCobbled = 0;
    int vines = 0;
    int seagrass = 0;
    int flowers = 0;
    int repeaters = 0;
    int poweredRepeaters = 0;
    int storageWeight = 0;
    int airColumns = 0;
    int airScore = 0;
    int geodeX = 0;
    int geodeY = 0;
    int geodeZ = 0;
    int geodeCount = 0;
};

struct Analysis {
    int deepslate = 0;
    int cobbledDeepslate = 0;
    int rotatedDeepslate = 0;
    int endStone = 0;
    int smartScore = 0;
    int baseScore = 0;
    int amethyst = 0;
    int calcite = 0;
    int budding = 0;
    double density = 0.0;
    double spread = 0.0;
    double airRatio = 0.0;
    int magicSpots = 0;
    int trialBlocks = 0;

    bool geode(int sensitivity) const {
        if (budding != 0) {
            return false;
        }
        const double step = sensitivity - 1;
        return static_cast<int>(kGeodeCount - step * kGeodeCountStep) <= amethyst &&
               static_cast<int>(kGeodeCalcite - step * kGeodeCalciteStep) <= calcite &&
               kGeodeDensity - step * kGeodeDensityStep <= density && spread <= step * kGeodeSpreadStep + kGeodeSpread &&
               airRatio <= step * kGeodeAirStep + kGeodeAir;
    }

    bool suspicious(const Settings &settings) const {
        if (settings.ignoreTrialChambers && trialBlocks >= kTrialThreshold) {
            return false;
        }
        const int sensitivity = std::clamp(settings.blockSensitivity, 1, 10);
        const int rounded = 6 - (sensitivity + 1) / 2;
        const int floored = 6 - sensitivity / 2;
        if (settings.deepslate && deepslate >= rounded) {
            return true;
        }
        if (settings.cobbledDeepslate && cobbledDeepslate >= floored) {
            return true;
        }
        if (settings.rotatedDeepslate && rotatedDeepslate >= rounded) {
            return true;
        }
        if (settings.endStone && endStone > 0) {
            return true;
        }
        if (settings.smartBase) {
            const int smart = std::clamp(settings.smartSensitivity, 1, 30);
            if (smartScore >= 31 - smart || baseScore >= 70 - 2 * smart) {
                return true;
            }
        }
        if (!settings.amethyst || budding != 0) {
            return false;
        }
        if (geode(std::clamp(settings.amethystSensitivity, 1, 10))) {
            return true;
        }
        return magicSpots >= kMagicSpotThreshold;
    }
};

bool shouldTrack(Signal signal, const Settings &settings) {
    switch (signal) {
    case SignalNone:
        return false;
    case SignalTrial:
        return true;
    case SignalDeepslate:
        return settings.deepslate;
    case SignalCobbledDeepslate:
        return settings.cobbledDeepslate || settings.smartBase;
    case SignalRotatedDeepslate:
        return settings.rotatedDeepslate;
    case SignalEndStone:
        return settings.endStone;
    default:
        break;
    }
    if (signal >= SignalCobblestone && signal <= SignalPoweredRepeater) {
        return settings.smartBase;
    }
    if (signal >= SignalBuddingAmethyst && signal <= SignalCalcite) {
        return settings.amethyst;
    }
    return false;
}

int workstationScore(const std::vector<BlockPos> &positions) {
    if (positions.size() < 3) {
        return 0;
    }
    std::set<BlockPos> remaining(positions.begin(), positions.end());
    int largest = 0;
    while (!remaining.empty()) {
        const auto start = *remaining.begin();
        remaining.erase(remaining.begin());
        std::vector<BlockPos> stack = {start};
        int size = 0;
        while (!stack.empty()) {
            const auto current = stack.back();
            stack.pop_back();
            ++size;
            for (const auto &offset : kNeighbourOffsets) {
                const auto neighbour = add(current, offset);
                if (remaining.erase(neighbour) != 0) {
                    stack.push_back(neighbour);
                }
            }
        }
        largest = std::max(largest, size);
    }
    return largest < 3 ? 0 : std::min(2 * largest, 12);
}

class Terrain {
public:
    Terrain(const BlockWorld &blocks) : blocks_(blocks) {
        const auto range = blocks.heightRange(blocks.dimension());
        minimumY_ = range.minimumY();
        maximumY_ = range.maximumY();
        dimension_ = blocks.dimension();
    }

    bool column(int chunkX, int chunkZ) const {
        return blocks_.columnRevision(chunkX, chunkZ) != 0;
    }

    bool inRange(int y) const {
        return y >= minimumY_ && y <= maximumY_;
    }

    int minimumY() const {
        return minimumY_;
    }

    int maximumY() const {
        return maximumY_;
    }

    int dimension() const {
        return dimension_;
    }

    std::optional<std::string> blockName(const BlockPos &position) const {
        if (!inRange(position.y) || !column(position.x >> 4, position.z >> 4)) {
            return std::nullopt;
        }
        const auto lookup = blocks_.blockAt(position.x, position.y, position.z);
        if (lookup.networkId == kImplicitAir || lookup.result == BlockLookupResult::NotLoaded) {
            return kAir;
        }
        return lookup.found() ? lookup.state->name : std::string();
    }

    Signal blockSignal(const BlockPos &position) const {
        if (!inRange(position.y) || !column(position.x >> 4, position.z >> 4)) {
            return SignalNone;
        }
        const auto lookup = blocks_.blockAt(position.x, position.y, position.z);
        if (!lookup.found()) {
            return SignalNone;
        }
        return signalOf(*lookup.state);
    }

    std::pair<bool, bool> knownAir(int x, int y, int z) const {
        if (!inRange(y)) {
            return {false, false};
        }
        const auto lookup = blocks_.blockAt(x, y, z);
        if (lookup.result == BlockLookupResult::NotLoaded || lookup.networkId == kImplicitAir ||
            uniformAir(x >> 4, y >> 4, z >> 4)) {
            return {false, false};
        }
        const auto name = lookup.found() ? lookup.state->name : std::string();
        return {name == kAir || name == kCaveAir, true};
    }

    Signal signalOf(const BlockState &state) const {
        if (state.name == kDeepslate) {
            const Tag *axis = state.states.get("pillar_axis");
            if (axis != nullptr && axis->getType() == Tag::Type::String && axis->asString() != "y") {
                return SignalRotatedDeepslate;
            }
            return SignalDeepslate;
        }
        return classify(state.name);
    }

    const BlockWorld &blocks() const {
        return blocks_;
    }

private:
    bool uniformAir(int chunkX, int subChunkY, int chunkZ) const {
        const std::array<int, 3> key{chunkX, subChunkY, chunkZ};
        const auto found = uniformAir_.find(key);
        if (found != uniformAir_.end()) {
            return found->second;
        }
        const bool uniform = blocks_.uniformAirSection(chunkX, subChunkY, chunkZ);
        uniformAir_.emplace(key, uniform);
        return uniform;
    }

    mutable std::map<std::array<int, 3>, bool> uniformAir_;
    const BlockWorld &blocks_;
    int minimumY_ = 0;
    int maximumY_ = 0;
    int dimension_ = 0;
};

class LightArea {
public:
    LightArea(const Terrain &terrain, const ChunkKey &centre)
        : terrain_(terrain), baseX_(centre.first - kLightAreaRadius), baseZ_(centre.second - kLightAreaRadius) {
        std::deque<std::pair<BlockPos, uint8_t>> queue;
        for (int chunkX = baseX_; chunkX < baseX_ + kLightAreaWidth; ++chunkX) {
            for (int chunkZ = baseZ_; chunkZ < baseZ_ + kLightAreaWidth; ++chunkZ) {
                if (!terrain_.column(chunkX, chunkZ)) {
                    continue;
                }
                for (int x = 0; x < 16; ++x) {
                    for (int z = 0; z < 16; ++z) {
                        for (int y = terrain_.minimumY(); y <= terrain_.maximumY(); ++y) {
                            const BlockPos position{chunkX * 16 + x, y, chunkZ * 16 + z};
                            const auto &name = cachedName(position);
                            const auto emission = blockLight(name).emission;
                            if (emission > 0) {
                                queue.push_back({position, emission});
                            }
                        }
                    }
                }
            }
        }
        while (!queue.empty()) {
            const auto [position, level] = queue.front();
            queue.pop_front();
            auto &current = light_[position];
            if (current >= level) {
                continue;
            }
            current = level;
            for (const auto &offset : kExposureOffsets) {
                const auto neighbour = add(position, offset);
                if (!terrain_.inRange(neighbour.y) || neighbour.x < baseX_ * 16 || neighbour.z < baseZ_ * 16 ||
                    neighbour.x >= (baseX_ + kLightAreaWidth) * 16 || neighbour.z >= (baseZ_ + kLightAreaWidth) * 16) {
                    continue;
                }
                const int filter = blockLight(cachedName(neighbour)).filter + 1;
                if (level > filter && light(neighbour) < level - filter) {
                    queue.push_back({neighbour, static_cast<uint8_t>(level - filter)});
                }
            }
        }
    }

    bool contains(const BlockPos &position) const {
        const int chunkX = position.x >> 4;
        const int chunkZ = position.z >> 4;
        return chunkX >= baseX_ && chunkX < baseX_ + kLightAreaWidth && chunkZ >= baseZ_ &&
               chunkZ < baseZ_ + kLightAreaWidth;
    }

    uint8_t light(const BlockPos &position) const {
        const auto found = light_.find(position);
        return found == light_.end() ? 0 : found->second;
    }

    std::string name(const BlockPos &position) {
        if (!contains(position)) {
            return {};
        }
        return cachedName(position);
    }

private:
    const std::string &cachedName(const BlockPos &position) {
        const auto found = names_.find(position);
        if (found != names_.end()) {
            return found->second;
        }
        std::string name = kAir;
        if (terrain_.inRange(position.y) && terrain_.column(position.x >> 4, position.z >> 4)) {
            const auto lookup = terrain_.blocks().blockAt(position.x, position.y, position.z);
            if (lookup.found()) {
                name = lookup.state->name;
            }
        }
        return names_.emplace(position, std::move(name)).first->second;
    }

    const Terrain &terrain_;
    int baseX_ = 0;
    int baseZ_ = 0;
    std::map<BlockPos, uint8_t> light_;
    std::map<BlockPos, std::string> names_;
};

class Analyser {
public:
    Analyser(const Terrain &terrain, const Settings &settings) : terrain_(terrain), settings_(settings) {
    }

    Analysis analyse(const ChunkKey &chunk, const EntitySignals &signals) {
        Analysis analysis;
        evidence_ = Evidence{};
        evidence_.entities = signals;
        int top = std::min(terrain_.maximumY(), kScanTop);
        int bottom = std::max(terrain_.minimumY(), 0);
        if (settings_.smartBase) {
            bottom = terrain_.minimumY();
            top = terrain_.maximumY();
        } else if (settings_.amethyst) {
            bottom = terrain_.minimumY();
        }
        if (settings_.smartBase) {
            airTopology(chunk);
        }
        scanChunk(chunk, bottom, top, analysis);
        const auto [strong, weak] = baseScores();
        analysis.smartScore = strong + std::min(strong, weak);
        analysis.baseScore = std::min(22 * evidence_.bees, 90) + std::min(evidence_.shallowCobbled / 2, 65) +
                             std::min(evidence_.vines / 4, 55) + std::min(evidence_.seagrass, 70) +
                             std::min(12 * evidence_.flowers, 75) +
                             std::min(28 * evidence_.poweredRepeaters + 16 * evidence_.repeaters, 90) +
                             std::min(18 * evidence_.storageWeight, 100);
        finishAmethystGeometry(analysis);
        if (settings_.amethyst && evidence_.geodeCount != 0) {
            const BlockPos centre{evidence_.geodeX / evidence_.geodeCount, evidence_.geodeY / evidence_.geodeCount,
                                  evidence_.geodeZ / evidence_.geodeCount};
            analysis.magicSpots = magicSpots(chunk, centre);
        }
        return analysis;
    }

private:
    void scanChunk(const ChunkKey &chunk, int bottom, int top, Analysis &analysis) {
        if (top < bottom || !terrain_.column(chunk.first, chunk.second)) {
            return;
        }
        const auto &blocks = terrain_.blocks();
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) {
                for (int y = bottom; y <= top; ++y) {
                    const BlockPos position{chunk.first * 16 + x, y, chunk.second * 16 + z};
                    const auto lookup = blocks.blockAt(position.x, position.y, position.z);
                    if (!lookup.found()) {
                        continue;
                    }
                    const auto signal = terrain_.signalOf(*lookup.state);
                    if (!shouldTrack(signal, settings_)) {
                        continue;
                    }
                    observe(analysis, position, lookup.state->name, signal);
                }
            }
        }
    }

    bool exposed(const BlockPos &position) const {
        for (const auto &offset : kExposureOffsets) {
            const auto neighbour = add(position, offset);
            if (!terrain_.inRange(neighbour.y)) {
                return true;
            }
            const auto name = terrain_.blockName(neighbour);
            if (!name) {
                continue;
            }
            if (airName(*name) || liquidName(*name)) {
                return true;
            }
        }
        return false;
    }

    bool longDeepslateRun(const BlockPos &position) {
        const int limit = position.y <= kLongRunDeepY ? kLongRunDeepLimit : kLongRunLimit;
        for (size_t axis = 0; axis < kRunAxes.size(); ++axis) {
            const auto &directions = kRunAxes[axis];
            if (directions[0].y != 0 && position.y <= 0) {
                continue;
            }
            const uint8_t computed = static_cast<uint8_t>(1u << axis);
            const uint8_t longRun = static_cast<uint8_t>(1u << (axis + 3));
            const uint8_t cached = evidence_.deepslateRuns[position];
            if ((cached & computed) != 0) {
                if ((cached & longRun) != 0) {
                    return true;
                }
                continue;
            }
            std::vector<BlockPos> visited = {position};
            int total = 1;
            for (const auto &direction : directions) {
                for (int step = 1; step < limit; ++step) {
                    const auto next = add(position, direction, step);
                    if (!terrain_.inRange(next.y) || terrain_.blockSignal(next) != SignalDeepslate) {
                        break;
                    }
                    if (visited.size() < kLongRunTrackLimit) {
                        visited.push_back(next);
                    }
                    ++total;
                }
            }
            for (const auto &entry : visited) {
                uint8_t flags = evidence_.deepslateRuns[entry] | computed;
                if (total >= limit) {
                    flags |= longRun;
                }
                evidence_.deepslateRuns[entry] = flags;
            }
            if (total >= limit) {
                return true;
            }
        }
        return false;
    }

    void observe(Analysis &analysis, const BlockPos &position, const std::string &name, Signal signal) {
        const int y = position.y;
        const bool visibleBand = y >= 0 && y <= kScanTop;
        switch (signal) {
        case SignalTrial:
            if (visibleBand) {
                ++analysis.trialBlocks;
            }
            break;
        case SignalDeepslate:
            if (visibleBand && !(settings_.ignoreExposed && exposed(position)) && !longDeepslateRun(position)) {
                ++analysis.deepslate;
            }
            break;
        case SignalCobbledDeepslate:
            if (visibleBand && !(settings_.ignoreExposed && exposed(position))) {
                ++analysis.cobbledDeepslate;
            }
            if (settings_.smartBase && y >= 0 && y <= 20) {
                ++evidence_.shallowCobbled;
            }
            break;
        case SignalRotatedDeepslate:
            if (visibleBand && !(settings_.ignoreExposed && exposed(position))) {
                ++analysis.rotatedDeepslate;
            }
            break;
        case SignalEndStone:
            if (visibleBand && terrain_.dimension() != kEndDimension && !(settings_.ignoreExposed && exposed(position))) {
                ++analysis.endStone;
            }
            break;
        case SignalDeepslateBricks:
            if (y < 0) {
                ++evidence_.deepslateBricks;
            }
            break;
        case SignalObsidian:
            if (y < 20) {
                ++evidence_.obsidian;
            }
            break;
        case SignalOre:
        case SignalDiamond:
            if (y <= 60) {
                evidence_.oreColumns[{position.x, position.z}].push_back(y);
                evidence_.ores.push_back(position);
                if (signal == SignalDiamond) {
                    evidence_.diamonds.push_back(position);
                }
            }
            break;
        case SignalPiston:
            if (y < 20) {
                ++evidence_.pistons;
            }
            break;
        case SignalStairs:
            if (y < 0) {
                ++evidence_.stairs;
            }
            break;
        case SignalHopper:
        case SignalChest:
            ++evidence_.storage;
            if (y < 0 && (name == "minecraft:chest" || name == "minecraft:trapped_chest")) {
                ++evidence_.chests;
            }
            if (signal == SignalChest) {
                evidence_.storageWeight += 2;
            }
            break;
        case SignalWorkstation:
        case SignalFurnace:
            if (y < 0) {
                evidence_.workstations.push_back(position);
            }
            evidence_.storageWeight += signal == SignalFurnace ? 2 : 1;
            break;
        case SignalBee:
            ++evidence_.bees;
            break;
        case SignalVine:
            ++evidence_.vines;
            break;
        case SignalSeagrass:
            if (y <= 70) {
                ++evidence_.seagrass;
            }
            break;
        case SignalFlower:
            if (y <= 50) {
                ++evidence_.flowers;
            }
            break;
        case SignalRepeater:
            ++evidence_.repeaters;
            break;
        case SignalPoweredRepeater:
            ++evidence_.repeaters;
            ++evidence_.poweredRepeaters;
            break;
        case SignalBuddingAmethyst:
            if (y >= kGeodeMinimumY && y <= kGeodeMaximumY) {
                ++analysis.budding;
                addGeode(position);
            }
            break;
        case SignalAmethyst:
            if (y >= kGeodeMinimumY && y <= kGeodeMaximumY) {
                ++analysis.amethyst;
                evidence_.amethyst.push_back(position);
                if (name == "minecraft:amethyst_block") {
                    addGeode(position);
                }
            }
            break;
        case SignalCalcite:
            if (y >= kGeodeMinimumY && y <= kGeodeMaximumY) {
                ++analysis.calcite;
            }
            break;
        default:
            break;
        }
    }

    void addGeode(const BlockPos &position) {
        evidence_.geodeX += position.x;
        evidence_.geodeY += position.y;
        evidence_.geodeZ += position.z;
        ++evidence_.geodeCount;
    }

    bool hiddenOre(const BlockPos &position) const {
        int covered = 0;
        for (const auto &offset : kNeighbourOffsets) {
            const auto neighbour = add(position, offset);
            if ((neighbour.x >> 4) != (position.x >> 4) || (neighbour.z >> 4) != (position.z >> 4)) {
                continue;
            }
            const auto name = terrain_.blockName(neighbour);
            if (kHiddenOreCover.count(name.value_or(std::string())) != 0) {
                ++covered;
            }
        }
        return covered >= 5;
    }

    std::pair<int, int> baseScores() const {
        int weak = 0;
        if (evidence_.deepslateBricks >= 4) {
            weak = std::min(evidence_.deepslateBricks >> 1, 5);
        }
        int strong = 0;
        if (evidence_.obsidian >= 3) {
            strong = std::min(evidence_.obsidian, 6);
        }
        if (!evidence_.diamonds.empty() && evidence_.storage != 0) {
            strong += 4;
        }
        int runs = 0;
        for (const auto &[column, heights] : evidence_.oreColumns) {
            auto sorted = heights;
            std::sort(sorted.begin(), sorted.end());
            int streak = 1;
            for (size_t index = 1; index < sorted.size(); ++index) {
                if (sorted[index] == sorted[index - 1] + 1) {
                    if (streak == 3) {
                        ++runs;
                    }
                    ++streak;
                } else {
                    streak = 1;
                }
            }
        }
        if (runs >= 2) {
            weak += runs;
        }
        int hidden = 0;
        for (const auto &ore : evidence_.ores) {
            if (hiddenOre(ore)) {
                hidden += 2;
            }
        }
        if (hidden >= 2) {
            weak += hidden;
        }
        if (evidence_.pistons >= 3) {
            strong += std::min(evidence_.pistons, 8);
        }
        if (evidence_.entities.mobs > 20) {
            weak += evidence_.entities.mobs / 5;
        }
        if (evidence_.entities.droppedItems >= 2) {
            strong += 2 * evidence_.entities.droppedItems;
        }
        if (evidence_.airScore >= 5) {
            weak += evidence_.airScore / 3;
        }
        if (evidence_.entities.polarBears > 0) {
            weak += evidence_.entities.polarBears;
        }
        if (evidence_.stairs >= 5) {
            weak += evidence_.stairs / 3;
        }
        if (evidence_.chests >= 10) {
            strong += std::min(evidence_.chests, 12);
        }
        if (evidence_.airColumns >= 2) {
            weak += 2 * evidence_.airColumns;
        }
        if (evidence_.storage >= 3) {
            strong += evidence_.storage;
        }
        return {strong + workstationScore(evidence_.workstations), weak};
    }

    void airTopology(const ChunkKey &chunk) {
        const int top = std::min(terrain_.maximumY(), kAirTop);
        if (top < terrain_.minimumY()) {
            return;
        }
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) {
                const int worldX = chunk.first * 16 + x;
                const int worldZ = chunk.second * 16 + z;
                int belowZero = 0;
                int score = 0;
                int run = 0;
                bool sealed = false;
                bool solidSeen = false;
                bool runOnSolid = false;
                for (int y = terrain_.minimumY(); y <= top; ++y) {
                    const auto [air, known] = terrain_.knownAir(worldX, y, worldZ);
                    if (!known) {
                        belowZero = 0;
                        run = 0;
                        sealed = false;
                        solidSeen = false;
                        runOnSolid = false;
                        continue;
                    }
                    if (air) {
                        const bool nextRunOnSolid = run != 0 ? runOnSolid : solidSeen;
                        if (y < 0) {
                            if (belowZero == 0) {
                                sealed = solidSeen;
                            }
                            ++belowZero;
                        }
                        ++run;
                        runOnSolid = nextRunOnSolid;
                        continue;
                    }
                    if (runOnSolid && run >= 12 && y < 20) {
                        score += run >> 2;
                    }
                    if (y < 0) {
                        sealed = false;
                        belowZero = 0;
                    }
                    run = 0;
                    solidSeen = true;
                    runOnSolid = false;
                }
                evidence_.airScore += score;
                if (sealed && belowZero >= 10) {
                    ++evidence_.airColumns;
                }
            }
        }
    }

    void finishAmethystGeometry(Analysis &analysis) const {
        const auto &positions = evidence_.amethyst;
        if (positions.empty()) {
            return;
        }
        double sumX = 0.0;
        double sumY = 0.0;
        double sumZ = 0.0;
        int lowest = positions.front().y;
        int highest = positions.front().y;
        for (const auto &position : positions) {
            sumX += position.x;
            sumY += position.y;
            sumZ += position.z;
            lowest = std::min(lowest, position.y);
            highest = std::max(highest, position.y);
        }
        const double count = static_cast<double>(positions.size());
        const double meanX = sumX / count;
        const double meanY = sumY / count;
        const double meanZ = sumZ / count;
        const int chunkX = positions.front().x >> 4;
        const int chunkZ = positions.front().z >> 4;
        int air = 0;
        int other = 0;
        for (const auto &position : positions) {
            const double dx = position.x - meanX;
            const double dy = position.y - meanY;
            const double dz = position.z - meanZ;
            analysis.spread += std::sqrt(dx * dx + dy * dy + dz * dz);
            for (const auto &offset : kNeighbourOffsets) {
                const auto neighbour = add(position, offset);
                if (neighbour.y < kGeodeMinimumY || neighbour.y > kGeodeMaximumY) {
                    continue;
                }
                if ((neighbour.x >> 4) != chunkX || (neighbour.z >> 4) != chunkZ) {
                    continue;
                }
                const auto name = terrain_.blockName(neighbour).value_or(std::string());
                if (name == kAir || name == kCaveAir || name == kVoidAir) {
                    ++air;
                } else if (classify(name) != SignalAmethyst) {
                    ++other;
                }
            }
        }
        analysis.density = count / (256.0 * (highest - lowest + 1));
        analysis.spread /= count;
        if (air + other != 0) {
            analysis.airRatio = static_cast<double>(air) / (air + other);
        }
    }

    int magicSpots(const ChunkKey &chunk, const BlockPos &centre) {
        LightArea area(terrain_, chunk);
        int count = 0;
        for (int dx = -kMagicSpotRadius; dx <= kMagicSpotRadius; ++dx) {
            for (int dy = -kMagicSpotRadius; dy <= kMagicSpotRadius; ++dy) {
                const int y = centre.y + dy;
                if (!terrain_.inRange(y)) {
                    continue;
                }
                for (int dz = -kMagicSpotRadius; dz <= kMagicSpotRadius; ++dz) {
                    if (!magicSpot(area, {centre.x + dx, y, centre.z + dz})) {
                        continue;
                    }
                    if (++count >= kMagicSpotThreshold) {
                        return count;
                    }
                }
            }
        }
        return count;
    }

    bool magicSpot(LightArea &area, const BlockPos &spot) const {
        const auto name = area.name(spot);
        if (name != kAir && name != kAmethystCluster) {
            return false;
        }
        if (area.light(spot) != 0) {
            return false;
        }
        std::optional<BlockPos> anchor;
        for (const auto &offset : kNeighbourOffsets) {
            const auto neighbour = add(spot, offset);
            if (!terrain_.inRange(neighbour.y)) {
                continue;
            }
            const auto level = area.light(neighbour);
            if (level > 4) {
                return false;
            }
            if (!anchor && level == 0 && area.name(neighbour) == kAir) {
                anchor = neighbour;
            }
        }
        if (!anchor) {
            return false;
        }
        for (const auto &offset : kNeighbourOffsets) {
            const auto neighbour = add(*anchor, offset);
            if (terrain_.inRange(neighbour.y) && area.light(neighbour) > 4) {
                return false;
            }
        }
        return true;
    }

    const Terrain &terrain_;
    const Settings &settings_;
    Evidence evidence_;
};

class SusChunkFinder final : public Module {
public:
    SusChunkFinder()
        : Module({"sus_chunk_finder", "SusChunkFinder", ModuleCategory::Visual,
                  "Find unusual blocks, base clues, or amethyst evidence", false, {"scf"}}),
          deepslate_(toggle("deepslate", "Detect Deepslate", false)),
          cobbledDeepslate_(toggle("cobbled_deepslate", "Detect Cobbled Deepslate", true)),
          rotatedDeepslate_(toggle("rotated_deepslate", "Detect Rotated Deepslate", true)),
          endStone_(toggle("end_stone", "Detect End Stone", false)),
          ignoreExposed_(toggle("ignore_exposed", "Ignore exposed clues", true)),
          ignoreTrialChambers_(toggle("ignore_trial_chambers", "Ignore trial chambers", true)),
          smartBase_(toggle("smart_base", "Smart Base Detection", true)),
          blockSensitivity_(integer("block_sensitivity", "Block Sensitivity", 5, 1, 10)),
          smartSensitivity_(integer("smart_sensitivity", "Smart Detection Sensitivity", 15, 1, 30)),
          amethyst_(toggle("amethyst", "Amethyst Detection", true)),
          amethystSensitivity_(integer("amethyst_sensitivity", "Amethyst Sensitivity", 5, 1, 10)),
          highlightColor_(choice("highlight_color", "Highlight Color", chunkHighlightColorNames(), "Green")),
          alpha_(integer("alpha", "Highlight Visibility", 7, 1, kChunkHighlightAlphaMaximum)),
          notificationMode_(choice("notification_mode", "Notification Mode", {"Chat", "Toast", "Both"}, "Both")),
          soundAlerts_(toggle("sound_alerts", "Sound Alerts", true)) {
    }

    void onEnable(ModuleContext &context) override {
        resetAll();
        sweep(context);
    }

    void onDisable(ModuleContext &) override {
        resetAll();
    }

    void onSettingsChanged(ModuleContext &context) override {
        resetAll();
        sweep(context);
    }

    void onTick(ModuleContext &context) override {
        const auto &blocks = context.blocks();
        const auto now = Clock::now();
        if (dimension_ != -1 && dimension_ != blocks.dimension()) {
            resetAll();
            sweep(context);
        }
        dimension_ = blocks.dimension();
        std::map<ChunkKey, uint64_t> loaded;
        blocks.forEachColumn([&loaded](int chunkX, int chunkZ, uint64_t revision) {
            loaded.emplace(ChunkKey{chunkX, chunkZ}, revision);
        });
        std::vector<ChunkKey> changed;
        for (const auto &[chunk, revision] : loaded) {
            const auto found = revisions_.find(chunk);
            if (found == revisions_.end() || found->second != revision) {
                revisions_[chunk] = revision;
                changed.push_back(chunk);
            }
        }
        markDirty(changed);
        if (lastCleanup_ == Clock::time_point{} || now - lastCleanup_ >= kCleanupInterval) {
            cleanup(loaded);
            lastCleanup_ = now;
        }
        if (nextEntityScan_ == Clock::time_point{}) {
            nextEntityScan_ = now + kEntityScanInterval;
        } else if (now >= nextEntityScan_) {
            nextEntityScan_ = now + kEntityScanInterval;
            std::map<ChunkKey, EntitySignals> signals;
            if (smartBase_.value()) {
                signals = collectEntities(context);
            }
            markDirty(replaceEntities(signals));
        }
        process(context, now);
    }

    void onDraw(ModuleContext &, ShapeCanvas &canvas) override {
        if (dimension_ == -1) {
            return;
        }
        const auto color = chunkHighlightColor(highlightColor_.value(), alpha_.value());
        for (const auto &chunk : flagged_) {
            drawChunkHighlight(canvas, "sus_chunk_finder:" + std::to_string(chunk.first) + ":" +
                                           std::to_string(chunk.second),
                               chunk.first, chunk.second, color);
        }
    }

private:
    Settings settings() const {
        Settings value;
        value.deepslate = deepslate_.value();
        value.cobbledDeepslate = cobbledDeepslate_.value();
        value.rotatedDeepslate = rotatedDeepslate_.value();
        value.endStone = endStone_.value();
        value.ignoreExposed = ignoreExposed_.value();
        value.ignoreTrialChambers = ignoreTrialChambers_.value();
        value.smartBase = smartBase_.value();
        value.blockSensitivity = blockSensitivity_.value();
        value.smartSensitivity = smartSensitivity_.value();
        value.amethyst = amethyst_.value();
        value.amethystSensitivity = amethystSensitivity_.value();
        return value;
    }

    void resetAll() {
        flagged_.clear();
        alerted_.clear();
        notifiedAt_.clear();
        recentAlerts_.clear();
        entitySignals_.clear();
        revisions_.clear();
        dirty_.clear();
        dimension_ = -1;
        lastCleanup_ = {};
        nextEntityScan_ = {};
    }

    void sweep(ModuleContext &context) {
        context.blocks().forEachColumn([this](int chunkX, int chunkZ, uint64_t) {
            dirty_.insert({chunkX, chunkZ});
        });
    }

    void markDirty(const std::vector<ChunkKey> &chunks) {
        for (const auto &chunk : chunks) {
            dirty_.insert(chunk);
            for (const auto &offset : kDependencyOffsets) {
                dirty_.insert({chunk.first + offset.first, chunk.second + offset.second});
            }
            for (int dx = -2; dx <= 2; ++dx) {
                for (int dz = -2; dz <= 2; ++dz) {
                    dirty_.insert({chunk.first + dx, chunk.second + dz});
                }
            }
        }
    }

    void cleanup(const std::map<ChunkKey, uint64_t> &loaded) {
        for (auto chunk = revisions_.begin(); chunk != revisions_.end();) {
            if (loaded.count(chunk->first) != 0) {
                ++chunk;
                continue;
            }
            flagged_.erase(chunk->first);
            alerted_.erase(chunk->first);
            notifiedAt_.erase(chunk->first);
            chunk = revisions_.erase(chunk);
        }
    }

    std::map<ChunkKey, EntitySignals> collectEntities(ModuleContext &context) const {
        std::map<ChunkKey, EntitySignals> result;
        const auto &world = context.world();
        const auto self = world.player().runtimeId;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == self) {
                continue;
            }
            const ChunkKey chunk{static_cast<int>(std::floor(entity.position.x)) >> 4,
                                 static_cast<int>(std::floor(entity.position.z)) >> 4};
            if (entity.kind == EntityKind::Item) {
                auto &signals = result[chunk];
                if (entity.position.y < 0.0f) {
                    ++signals.droppedItems;
                }
                ++signals.mobs;
                continue;
            }
            EntitySignals signals = result.count(chunk) != 0 ? result[chunk] : EntitySignals{};
            if (entity.identifier == "minecraft:polar_bear") {
                signals.polarBears += 3;
            }
            if (!entity.isPlayer()) {
                ++signals.mobs;
            }
            if (!(signals == EntitySignals{})) {
                result[chunk] = signals;
            }
        }
        return result;
    }

    std::vector<ChunkKey> replaceEntities(const std::map<ChunkKey, EntitySignals> &signals) {
        std::set<ChunkKey> changed;
        for (const auto &[chunk, value] : signals) {
            const auto found = entitySignals_.find(chunk);
            if (found == entitySignals_.end() || !(found->second == value)) {
                changed.insert(chunk);
            }
        }
        for (const auto &[chunk, value] : entitySignals_) {
            if (signals.count(chunk) == 0) {
                changed.insert(chunk);
            }
        }
        entitySignals_ = signals;
        return {changed.begin(), changed.end()};
    }

    void process(ModuleContext &context, Clock::time_point now) {
        if (dirty_.empty()) {
            return;
        }
        const auto current = settings();
        const Terrain terrain(context.blocks());
        Analyser analyser(terrain, current);
        size_t processed = 0;
        while (!dirty_.empty() && processed < kChunksPerTick) {
            const auto chunk = *dirty_.begin();
            dirty_.erase(dirty_.begin());
            if (!terrain.column(chunk.first, chunk.second)) {
                continue;
            }
            ++processed;
            const auto found = entitySignals_.find(chunk);
            const auto analysis = analyser.analyse(chunk, found == entitySignals_.end() ? EntitySignals{} : found->second);
            commit(context, chunk, analysis.suspicious(current), now);
        }
    }

    bool shouldNotify(const ChunkKey &chunk, Clock::time_point now) {
        const auto last = notifiedAt_.find(chunk);
        if (last != notifiedAt_.end() && now - last->second < kNotifyCooldown) {
            return false;
        }
        while (!recentAlerts_.empty() && recentAlerts_.front() < now - kAlertWindow) {
            recentAlerts_.pop_front();
        }
        return recentAlerts_.size() < kAlertLimit;
    }

    void commit(ModuleContext &context, const ChunkKey &chunk, bool suspicious, Clock::time_point now) {
        if (!suspicious) {
            flagged_.erase(chunk);
            alerted_.erase(chunk);
            return;
        }
        flagged_.insert(chunk);
        if (alerted_.count(chunk) != 0 || !shouldNotify(chunk, now)) {
            return;
        }
        notify(context, chunk);
        alerted_.insert(chunk);
        notifiedAt_[chunk] = now;
        recentAlerts_.push_back(now);
    }

    void notify(ModuleContext &context, const ChunkKey &chunk) {
        const int x = 16 * chunk.first;
        const int z = 16 * chunk.second;
        const auto &mode = notificationMode_.value();
        if (mode != "Toast") {
            context.message(chat::code('6') + "SusChunkFinder: " + chat::green() +
                            trf(context, "Suspicious chunk at {0}",
                                {chat::code('6') + "[" + std::to_string(x) + ", " + std::to_string(z) + "]"}));
        }
        if (mode != "Chat") {
            const auto where = "[" + std::to_string(x) + ", " + std::to_string(z) + "]";
            solar::notify(context, "SusChunkFinder", trf(context, "Suspicious chunk {0}", {where}));
        }
        if (soundAlerts_.value()) {
            const auto &position = context.world().player().position;
            PlaySoundPacket sound;
            sound.mSound = "random.orb";
            sound.mPosition = {position.x, position.y, position.z};
            sound.mVolume = 1.2f;
            sound.mPitch = 1.2f;
            context.sendToPlayer(sound);
        }
    }

    ToggleSetting &deepslate_;
    ToggleSetting &cobbledDeepslate_;
    ToggleSetting &rotatedDeepslate_;
    ToggleSetting &endStone_;
    ToggleSetting &ignoreExposed_;
    ToggleSetting &ignoreTrialChambers_;
    ToggleSetting &smartBase_;
    IntegerSetting &blockSensitivity_;
    IntegerSetting &smartSensitivity_;
    ToggleSetting &amethyst_;
    IntegerSetting &amethystSensitivity_;
    ChoiceSetting &highlightColor_;
    IntegerSetting &alpha_;
    ChoiceSetting &notificationMode_;
    ToggleSetting &soundAlerts_;
    std::set<ChunkKey> flagged_;
    std::set<ChunkKey> alerted_;
    std::map<ChunkKey, Clock::time_point> notifiedAt_;
    std::deque<Clock::time_point> recentAlerts_;
    std::map<ChunkKey, EntitySignals> entitySignals_;
    std::map<ChunkKey, uint64_t> revisions_;
    std::set<ChunkKey> dirty_;
    int dimension_ = -1;
    Clock::time_point lastCleanup_{};
    Clock::time_point nextEntityScan_{};
};

SOLAR_MODULE(SusChunkFinder);

}
}
