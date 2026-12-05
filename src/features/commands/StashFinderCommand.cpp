#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace solar {
namespace {

constexpr int kDefaultRadius = 128;
constexpr int kMaximumRadius = 256;
constexpr int kMaximumAllRadius = 128;
constexpr int kDefaultLimit = 100;
constexpr int kMaximumLimit = 300;
const std::string kAll = "all";
const std::string kDeepslate = "minecraft:deepslate";
const std::string kRotatedDeepslate = "minecraft:rotated_deepslate";
const std::string kDoubleChest = "double_chest";
const std::vector<std::pair<int, int>> kChestOffsets = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

struct Target {
    std::string key;
    std::string label;
    std::vector<std::string> names;
    bool rotatedOnly = false;
    bool doubleChest = false;
};

struct Match {
    std::string name;
    BlockPos position;
    int64_t distanceSquared = 0;
};

std::vector<std::string> shulkerNames() {
    std::vector<std::string> names = {"minecraft:undyed_shulker_box"};
    for (const auto *colour : {"white", SOLAR_TEXT("orange"), "magenta", "light_blue", "yellow", "lime", "pink", "gray",
                               "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black"}) {
        names.push_back(std::string("minecraft:") + colour + "_shulker_box");
    }
    return names;
}

const std::vector<Target> &targets() {
    static const std::vector<Target> list = {
        {kAll, SOLAR_TEXT("all"), {}},
        {"chest", SOLAR_TEXT("chests"), {"minecraft:chest", "minecraft:trapped_chest"}},
        {"barrel", SOLAR_TEXT("barrels"), {"minecraft:barrel"}},
        {"bookshelf", SOLAR_TEXT("bookshelves"), {"minecraft:bookshelf"}},
        {"shulker", SOLAR_TEXT("shulkers"), shulkerNames()},
        {"ender_chest", SOLAR_TEXT("ender chests"), {"minecraft:ender_chest"}},
        {"hopper", SOLAR_TEXT("hoppers"), {"minecraft:hopper"}},
        {"dispenser", SOLAR_TEXT("dispensers"), {"minecraft:dispenser"}},
        {"dropper", SOLAR_TEXT("droppers"), {"minecraft:dropper"}},
        {"furnace", SOLAR_TEXT("furnaces"), {"minecraft:furnace"}},
        {"blast_furnace", SOLAR_TEXT("blast furnaces"), {"minecraft:blast_furnace"}},
        {"smoker", SOLAR_TEXT("smokers"), {"minecraft:smoker"}},
        {"brewing_stand", SOLAR_TEXT("brewing stands"), {"minecraft:brewing_stand"}},
        {"composter", SOLAR_TEXT("composters"), {"minecraft:composter"}},
        {"crafter", SOLAR_TEXT("crafters"), {"minecraft:crafter"}},
        {"spawner", SOLAR_TEXT("spawners"), {"minecraft:mob_spawner", "minecraft:monster_spawner", "minecraft:spawner"}},
        {"bed", SOLAR_TEXT("beds"), {"minecraft:bed"}},
        {"beacon", SOLAR_TEXT("beacons"), {"minecraft:beacon"}},
        {"crafting_table", SOLAR_TEXT("crafting tables"), {"minecraft:crafting_table"}},
        {"deepslate", SOLAR_TEXT("deepslate"), {kDeepslate}},
        {"rotated_deepslate", SOLAR_TEXT("rotated_deepslate"), {kDeepslate}, true},
        {kDoubleChest, SOLAR_TEXT("double chests"), {"minecraft:chest", "minecraft:trapped_chest"}, false, true},
    };
    return list;
}

std::optional<Target> targetFor(const std::string &key) {
    for (auto target : targets()) {
        if (target.key != key) {
            continue;
        }
        if (key == kAll) {
            std::set<std::string> unique;
            for (const auto &other : targets()) {
                if (other.key == kAll || other.key == "deepslate" || other.key == "rotated_deepslate") {
                    continue;
                }
                unique.insert(other.names.begin(), other.names.end());
            }
            target.names.assign(unique.begin(), unique.end());
            target.names.push_back(kDeepslate);
            target.rotatedOnly = true;
        }
        return target;
    }
    return std::nullopt;
}

bool closer(const Match &left, const Match &right) {
    return std::make_tuple(left.distanceSquared, left.name, left.position.y, left.position.x, left.position.z) <
           std::make_tuple(right.distanceSquared, right.name, right.position.y, right.position.x, right.position.z);
}

bool rotated(const BlockState &state) {
    const Tag *axis = state.states.get("pillar_axis");
    return axis != nullptr && axis->getType() == Tag::Type::String && axis->asString() != "y";
}

class StashFinderCommand final : public Command {
public:
    StashFinderCommand()
        : Command({"stashfinder", {}, "Find nearby storage blocks (Shulker, chests, barrels...)",
                   "[target] [radius] [limit]"}) {
    }

    void execute(CommandContext &context) override {
        const auto key = context.count() > 0 ? context.argument(0) : kAll;
        const auto target = targetFor(key);
        if (!target) {
            context.error(trf(context.session(), "Unknown stash target \"{0}\"", {key}));
            return;
        }
        const int maximumRadius = target->key == kAll ? kMaximumAllRadius : kMaximumRadius;
        int radius = kDefaultRadius;
        int limit = kDefaultLimit;
        try {
            if (context.count() > 1) {
                radius = std::stoi(context.argument(1));
            }
            if (context.count() > 2) {
                limit = std::stoi(context.argument(2));
            }
        } catch (const std::exception &) {
            throw CommandUsageError("Radius and limit must be numbers.");
        }
        if (radius <= 0 || radius > maximumRadius) {
            context.error(trf(context.session(), "Radius must be between 1 and {0}.", {std::to_string(maximumRadius)}));
            return;
        }
        if (limit < 1 || limit > kMaximumLimit) {
            context.error(trf(context.session(), "Limit must be between 1 and {0}.", {std::to_string(kMaximumLimit)}));
            return;
        }
        const auto &session = context.session();
        context.reply(chat::code('6') + "StashFinder: " + chat::gray() +
                      trf(session, "scanning within radius {0}...",
                          {chat::code('6') + std::to_string(radius) + chat::gray()}));
        int count = 0;
        auto matches = scan(context.session(), *target, radius, count);
        context.reply(chat::code('6') + "StashFinder: " +
                      trf(session, "{0} matches for {1} within radius {2}",
                          {std::to_string(count), tr(session, target->label), std::to_string(radius)}));
        std::sort(matches.begin(), matches.end(), closer);
        const int shown = std::min(static_cast<int>(matches.size()), limit);
        for (int index = 0; index < shown; ++index) {
            const auto &match = matches[static_cast<size_t>(index)];
            auto name = match.name;
            if (name.compare(0, 10, "minecraft:") == 0) {
                name = name.substr(10);
            }
            char distance[32];
            std::snprintf(distance, sizeof(distance), "%.1f", std::sqrt(static_cast<double>(match.distanceSquared)));
            context.reply(chat::gray() + "- " +
                          trf(session, "{0} at {1} ({2}m)",
                              {chat::code('6') + name + chat::gray(),
                               chat::code('f') + std::to_string(match.position.x) + ", " +
                                   std::to_string(match.position.y) + ", " + std::to_string(match.position.z) +
                                   chat::gray(),
                               chat::code('6') + distance + chat::gray()}));
        }
        if (shown < count) {
            context.reply(chat::gray() + trf(session, "... and {0} more (increase limit to show more)",
                                             {chat::code('6') + std::to_string(count - shown) + chat::gray()}));
        }
    }

private:
    static std::vector<Match> scan(ModuleContext &session, const Target &target, int radius, int &count) {
        const auto &player = session.world().player();
        const int originX = static_cast<int>(std::floor(player.position.x));
        const int originY = static_cast<int>(std::floor(player.position.y));
        const int originZ = static_cast<int>(std::floor(player.position.z));
        const auto &blocks = session.blocks();
        const auto range = blocks.heightRange(player.dimensionId);
        const int minimumY = std::max(originY - radius, range.minimumY());
        const int maximumY = std::min(originY + radius, range.maximumY());
        const std::set<std::string> wanted(target.names.begin(), target.names.end());
        const auto found = blocks.findLoaded([&wanted, &target](const BlockState &state) {
            if (wanted.count(state.name) == 0) {
                return false;
            }
            return !(target.rotatedOnly && state.name == kDeepslate && !rotated(state));
        });
        const int64_t radiusSquared = static_cast<int64_t>(radius) * radius;
        std::vector<Match> matches;
        std::map<std::tuple<int, int, int>, std::string> chests;
        count = 0;
        for (const auto &position : found) {
            if (position.y < minimumY || position.y > maximumY) {
                continue;
            }
            const int64_t dx = position.x - originX;
            const int64_t dy = position.y - originY;
            const int64_t dz = position.z - originZ;
            const int64_t distanceSquared = dx * dx + dy * dy + dz * dz;
            if (distanceSquared > radiusSquared) {
                continue;
            }
            const auto name = blockNameAt(blocks, position.x, position.y, position.z).value_or("");
            if (target.doubleChest) {
                chests[{position.x, position.y, position.z}] = name;
                continue;
            }
            ++count;
            matches.push_back({name == kDeepslate && target.rotatedOnly ? kRotatedDeepslate : name, position,
                               distanceSquared});
        }
        if (target.doubleChest) {
            for (const auto &[key, name] : chests) {
                const auto [x, y, z] = key;
                bool canonical = false;
                for (const auto &[offsetX, offsetZ] : kChestOffsets) {
                    const auto partner = chests.find({x + offsetX, y, z + offsetZ});
                    if (partner == chests.end() || partner->second != name) {
                        continue;
                    }
                    canonical = x != x + offsetX ? x < x + offsetX : z < z + offsetZ;
                    break;
                }
                if (!canonical) {
                    continue;
                }
                const int64_t dx = x - originX;
                const int64_t dy = y - originY;
                const int64_t dz = z - originZ;
                ++count;
                matches.push_back({kDoubleChest, {x, y, z}, dx * dx + dy * dy + dz * dz});
            }
        }
        return matches;
    }
};

SOLAR_COMMAND(StashFinderCommand);

}
}
