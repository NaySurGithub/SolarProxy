#include "solar/core/ChatStyle.h"
#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/pathfinding/PathfindSafety.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
constexpr std::chrono::milliseconds kScanInterval{500};
constexpr std::chrono::seconds kRetryDelay{30};

const std::map<std::string, std::string> kOreDrops = {
    {"coal_ore", "coal"},
    {"deepslate_coal_ore", "coal"},
    {"iron_ore", "raw_iron"},
    {"deepslate_iron_ore", "raw_iron"},
    {"copper_ore", "raw_copper"},
    {"deepslate_copper_ore", "raw_copper"},
    {"gold_ore", "raw_gold"},
    {"deepslate_gold_ore", "raw_gold"},
    {"nether_gold_ore", "gold_nugget"},
    {"diamond_ore", "diamond"},
    {"deepslate_diamond_ore", "diamond"},
    {"emerald_ore", "emerald"},
    {"deepslate_emerald_ore", "emerald"},
    {"lapis_ore", "lapis_lazuli"},
    {"deepslate_lapis_ore", "lapis_lazuli"},
    {"redstone_ore", "redstone"},
    {"lit_redstone_ore", "redstone"},
    {"deepslate_redstone_ore", "redstone"},
    {"lit_deepslate_redstone_ore", "redstone"},
    {"quartz_ore", "quartz"},
    {"nether_quartz_ore", "quartz"},
    {"ancient_debris", "ancient_debris"},
};

const std::vector<std::string> kProtectedBlocks = {
    "minecraft:bedrock",       "minecraft:chest",
    "minecraft:trapped_chest", "minecraft:ender_chest",
    "minecraft:barrel",        "minecraft:spawner",
    "minecraft:mob_spawner",   "minecraft:vault",
    "minecraft:trial_spawner", "minecraft:reinforced_deepslate",
    "minecraft:shulker_box",   "minecraft:undyed_shulker_box",
    "minecraft:furnace",       "minecraft:lit_furnace",
    "minecraft:blast_furnace", "minecraft:lit_blast_furnace",
    "minecraft:smoker",        "minecraft:lit_smoker",
    "minecraft:hopper",        "minecraft:dispenser",
    "minecraft:dropper",       "minecraft:brewing_stand",
};

std::string normalized(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    const auto first = name.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    name = name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1);
    std::replace(name.begin(), name.end(), ' ', '_');
    if (name.compare(0, 10, "minecraft:") == 0) {
        name.erase(0, 10);
    }
    return name;
}

std::string dropFor(const std::string &name) {
    const auto found = kOreDrops.find(normalized(name));
    return found == kOreDrops.end() ? name : "minecraft:" + found->second;
}

MiningToolPolicy harvestPolicy(const std::string &name) {
    return dropFor(name) != name ? MiningToolPolicy::HarvestWithoutSilkTouch : MiningToolPolicy::Harvest;
}

double distanceSquared(const Position &left, const Position &right) {
    const double x = left.x - right.x;
    const double y = left.y - right.y;
    const double z = left.z - right.z;
    return x * x + y * y + z * z;
}

Position center(const BlockPos &block) {
    return {block.x + 0.5, block.y + 0.5, block.z + 0.5};
}

Position feet(ModuleContext &context) {
    const auto position = context.world().player().feetPosition();
    return {position.x, position.y, position.z};
}

class AutoMine final : public Module {
public:
    AutoMine()
        : Module({"auto_mine", "AutoMine", ModuleCategory::World, "Mines and collects resources in survival."}),
          radius_(integer("radius", "Search Radius", 32, 1, 256)),
          block_(text("block", "Target Block", "minecraft:diamond_ore", 128)),
          autoEat_(toggle("auto_eat", "Auto Eat", false)),
          minHearts_(decimal("min_hearts", "Min Hearts", 6.0, 0.0, 10.0, 0.5)),
          count_(integer("count", "Item Count", 0, 0, 100000)), minVein_(integer("min_vein", "Min Vein", 1, 1, 64)),
          pickup_(toggle("pickup", "Pickup", true)) {
        block_.setHint("Ore or block identifier; coal includes both coal ore variants; ores includes every ore");
        radius_.setHint("Search distance around the player; teleport between veins and collect their drops");
        count_.setHint("Collect this many additional items in your inventory; 0 keeps mining");
        minVein_.setHint("Minimum connected vein size when choosing a new vein");
        pickup_.setHint("Collect drops after mining; always enabled for a finite item goal");
        setUsages({"block <block>"});
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) {
            worldReset_ = true;
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) {
            worldReset_ = true;
        });
        onServerPacket<RespawnPacket>([this](RespawnPacket &packet, PacketEvent &event) {
            if (packet.mState == RespawnPacket::State::ServerReady &&
                (packet.mRuntimeActorId == 0 || packet.mRuntimeActorId == event.context().world().player().runtimeId)) {
                worldReset_ = true;
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        reset(context);
        filter_ = normalized(block_.value());
        if (filter_.empty()) {
            fail(context, "Set a target block first.");
            return;
        }
        const auto &player = context.world().player();
        if (!player.initialized || player.health <= 0.0f || player.gameMode != 0) {
            fail(context, "Start AutoMine while alive in survival mode.");
            return;
        }
        dimension_ = player.dimensionId;
        playerId_ = player.runtimeId;
        for (int slot = 0; slot < Inventory::kInventorySize; ++slot) {
            const auto &item = context.inventory().item({ContainerKind::Inventory, slot});
            if (!item.isAir()) {
                initialCounts_[itemIdentifier(item)] += item.mCount;
            }
        }
        for (const auto &[ore, drop] : kOreDrops) {
            if (matches("minecraft:" + ore)) {
                wantedDrops_.insert("minecraft:" + drop);
            }
        }
        if (wantedDrops_.empty()) {
            wantedDrops_.insert(block_.value().find(':') == std::string::npos ? "minecraft:" + filter_
                                                                              : block_.value());
        }
        context.message(chat::green() + "AutoMine started: " + block_.value() +
                        (count_.value() > 0 ? "; collect " + std::to_string(count_.value()) + " items." : "."));
    }

    void onDisable(ModuleContext &context) override {
        const int collected = collected_;
        reset(context);
        if (!silentStop_) {
            context.message(chat::gray() + "AutoMine stopped; collected " + std::to_string(collected) + " items.");
        }
        silentStop_ = false;
    }

    void onSettingsChanged(ModuleContext &context) override {
        onEnable(context);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.size() != 2 || arguments.front() != "block") {
            return false;
        }
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, block_, arguments[1]);
        }
        return true;
    }

    std::string arrayInfo() const override {
        return count_.value() > 0
                   ? std::to_string(std::min(collected_, count_.value())) + "/" + std::to_string(count_.value())
                   : block_.value();
    }

    void onTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (worldReset_ || !player.initialized || player.runtimeId != playerId_ || player.dimensionId != dimension_ ||
            player.health <= 0.0f || player.gameMode != 0) {
            fail(context, "Player, world or game mode changed.");
            return;
        }
        const auto now = Clock::now();
        if (acknowledgement_ && stage_ == Stage::Clearing) {
            if (acknowledgement_->result || now >= interactionDeadline_) {
                finishInteraction(context);
            }
            return;
        }
        if (!acknowledgement_ && now >= nextActionAt_ && !context.interactor().busy() &&
            !context.inventory().pending() && clearStandingSpace(context)) {
            return;
        }
        updateProgress(context);
        if (count_.value() > 0 && collected_ >= count_.value()) {
            context.message(chat::green() + "AutoMine complete: collected " + std::to_string(collected_) + "/" +
                            std::to_string(count_.value()) + " items.");
            stop(context);
            return;
        }
        const auto conflict = pathfindMovementConflict(context, "auto_mine");
        if (!conflict.empty()) {
            interrupt(context);
            status(context, "Paused: disable " + conflict + " to continue.");
            return;
        }
        if (tickEating(context)) {
            return;
        }
        if (minHearts_.value() > 0.0 && player.health <= minHearts_.value() * 2.0) {
            interrupt(context);
            status(context, "Paused: low health. Heal to continue.");
            return;
        }
        if (context.automation().eating || context.inventory().openContainer()) {
            interrupt(context);
            return;
        }
        if (now >= nextScanAt_) {
            refreshMap(context);
            nextScanAt_ = now + kScanInterval;
        }
        if (acknowledgement_) {
            if (!acknowledgement_->result && now < interactionDeadline_) {
                return;
            }
            finishInteraction(context);
            return;
        }
        if (now < nextActionAt_ || context.inventory().pending() || context.interactor().busy() ||
            context.teleporter().pathActive() || context.teleporter().tweening()) {
            return;
        }
        if (stage_ == Stage::Collecting) {
            if (beginPickup(context)) {
                return;
            }
            stage_ = Stage::Idle;
        }
        if (needsPickup() && beginPickup(context)) {
            return;
        }
        const auto target = nextTarget(context);
        if (target) {
            beginMining(context, *target);
        } else {
            explore(context);
        }
    }

private:
    enum class Stage { Idle, Mining, Clearing, Collecting };
    struct Acknowledgement {
        std::optional<InteractionResult> result;
    };
    struct Column {
        uint64_t revision = 0;
        std::vector<BlockPos> ores;
    };

    void stop(ModuleContext &context) {
        silentStop_ = true;
        if (auto *host = context.moduleHost()) {
            host->setEnabled(*this, false);
        } else {
            reset(context);
        }
    }

    void fail(ModuleContext &context, const std::string &reason) {
        context.message(chat::red() + "AutoMine stopped: " + reason);
        stop(context);
    }

    void interrupt(ModuleContext &context) {
        acknowledgement_.reset();
        if (interactionId_) {
            context.interactor().cancelOwned(interactionId_);
            interactionId_ = 0;
        }
        stage_ = Stage::Idle;
        target_.reset();
    }

    void reset(ModuleContext &context) {
        interrupt(context);
        if (escapePosition_) {
            NavigationWorld terrain(context.blocks());
            const auto current = feet(context);
            if (!terrain.clear({float(current.x), float(current.y), float(current.z)}, false)) {
                teleportTo(context, *escapePosition_);
            }
            escapePosition_.reset();
        }
        if (eating_) {
            context.sendToServer(releaseItemTransaction(eatSlot_,
                                                        context.inventory().item({ContainerKind::Inventory, eatSlot_}),
                                                        context.world().player().position));
            context.inventory().equip(originalSlot_, true);
            context.automation().eating = false;
        }
        eating_ = false;
        worldReset_ = false;
        columns_.clear();
        ores_.clear();
        vein_.clear();
        failedBlocks_.clear();
        failedItems_.clear();
        initialCounts_.clear();
        wantedDrops_.clear();
        visited_.clear();
        collected_ = 0;
        reportedCollected_ = 0;
        explorationTurn_ = 0;
        nextActionAt_ = {};
        nextScanAt_ = {};
        nextFoodAt_ = {};
        nextProgressAt_ = {};
        nextStatusAt_ = {};
        lastStatus_.clear();
    }

    void status(ModuleContext &context, const std::string &text) {
        if (text == lastStatus_ && Clock::now() < nextStatusAt_) {
            return;
        }
        lastStatus_ = text;
        nextStatusAt_ = Clock::now() + std::chrono::seconds{8};
        context.message(chat::gray() + "AutoMine: " + text);
    }

    bool matches(const std::string &name) const {
        const auto shortName = normalized(name);
        if (filter_ == "ores" || filter_ == "all") {
            return kOreDrops.count(shortName) != 0;
        }
        static const std::set<std::string> resources = {
            "coal",   "iron",         "copper",   "gold",     "diamond",    "emerald",     "lapis",         "redstone",
            "quartz", "lapis_lazuli", "raw_iron", "raw_gold", "raw_copper", "gold_nugget", "ancient_debris"};
        if (resources.count(filter_)) {
            const auto ore = kOreDrops.find(shortName);
            return ore != kOreDrops.end() && (shortName.find(filter_) != std::string::npos || ore->second == filter_);
        }
        return shortName.find(filter_) != std::string::npos;
    }

    bool needsPickup() const {
        return pickup_.value() || count_.value() > 0;
    }

    void updateProgress(ModuleContext &context) {
        if (context.inventory().pending()) {
            return;
        }
        int collected = 0;
        for (const auto &name : wantedDrops_) {
            const auto initial = initialCounts_.find(name);
            collected +=
                std::max(0, context.inventory().count(name) - (initial == initialCounts_.end() ? 0 : initial->second));
        }
        collected_ = collected;
        if (collected_ != reportedCollected_ && Clock::now() >= nextProgressAt_) {
            reportedCollected_ = collected_;
            nextProgressAt_ = Clock::now() + std::chrono::seconds{2};
            context.message(chat::gray() + "AutoMine collected " + std::to_string(collected_) +
                            (count_.value() > 0 ? "/" + std::to_string(count_.value()) : "") + " items.");
        }
    }

    void refreshMap(ModuleContext &context) {
        std::map<std::pair<int, int>, Column> next;
        context.blocks().forEachColumn([&](int x, int z, uint64_t revision) {
            const auto key = std::make_pair(x, z);
            const auto found = columns_.find(key);
            if (found != columns_.end() && found->second.revision == revision) {
                next[key] = std::move(found->second);
            } else {
                next[key] = {revision, context.blocks().findInColumn(x, z, [this](const BlockState &state) {
                                 return matches(state.name);
                             })};
            }
        });
        columns_ = std::move(next);
        ores_.clear();
        for (const auto &[key, column] : columns_) {
            ores_.insert(column.ores.begin(), column.ores.end());
        }
        expireFailures(failedBlocks_);
        expireFailures(failedItems_);
    }

    template <class Key> static void expireFailures(std::map<Key, Clock::time_point> &failures) {
        for (auto it = failures.begin(); it != failures.end();) {
            if (it->second <= Clock::now()) {
                it = failures.erase(it);
            } else {
                ++it;
            }
        }
    }

    bool available(ModuleContext &context, const BlockPos &block) const {
        const auto lookup = context.blocks().blockAt(block.x, block.y, block.z);
        return lookup.found() && lookup.state && matches(lookup.state->name) && !failedBlocks_.count(block);
    }

    std::optional<BlockPos> nextTarget(ModuleContext &context) {
        while (!vein_.empty()) {
            const auto target = vein_.front();
            vein_.pop_front();
            if (available(context, target)) {
                return target;
            }
        }
        const auto current = feet(context);
        const double radius = radius_.value();
        std::set<BlockPos> remaining;
        for (const auto &ore : ores_) {
            if (distanceSquared(current, center(ore)) <= radius * radius && available(context, ore)) {
                remaining.insert(ore);
            }
        }
        std::vector<BlockPos> best;
        double bestDistance = std::numeric_limits<double>::max();
        while (!remaining.empty()) {
            std::vector<BlockPos> component{*remaining.begin()};
            remaining.erase(remaining.begin());
            double nearest = std::numeric_limits<double>::max();
            for (size_t index = 0; index < component.size(); ++index) {
                const auto block = component[index];
                nearest = std::min(nearest, distanceSquared(current, center(block)));
                for (int x = -1; x <= 1; ++x) {
                    for (int y = -1; y <= 1; ++y) {
                        for (int z = -1; z <= 1; ++z) {
                            const BlockPos neighbour{block.x + x, block.y + y, block.z + z};
                            if (remaining.erase(neighbour)) {
                                component.push_back(neighbour);
                            }
                        }
                    }
                }
            }
            if (component.size() >= static_cast<size_t>(minVein_.value()) && nearest < bestDistance) {
                best = std::move(component);
                bestDistance = nearest;
            }
        }
        std::sort(best.begin(), best.end(), [&](const BlockPos &a, const BlockPos &b) {
            return distanceSquared(current, center(a)) < distanceSquared(current, center(b));
        });
        vein_.assign(best.begin(), best.end());
        if (vein_.empty()) {
            return std::nullopt;
        }
        const auto target = vein_.front();
        vein_.pop_front();
        return target;
    }

    bool teleportTo(ModuleContext &context, const Position &destination) {
        const auto current = feet(context);
        if (distanceSquared(current, destination) < 0.04) {
            return false;
        }
        NavigationWorld terrain(context.blocks());
        const MotionVector currentFeet{float(current.x), float(current.y), float(current.z)};
        if (terrain.safe(currentFeet, false) && terrain.clear(currentFeet, false) && terrain.supported(currentFeet)) {
            escapePosition_ = current;
        }
        if (!context.teleporter().teleport({destination.x, destination.y + kPlayerEyeHeight, destination.z})) {
            return false;
        }
        context.flushServer();
        nextActionAt_ = Clock::now() + std::chrono::milliseconds{std::max(150, context.pingMs() * 2)};
        return true;
    }

    bool miningPosition(ModuleContext &context, const BlockPos &target) {
        NavigationWorld terrain(context.blocks());
        const auto current = feet(context);
        const auto eye = context.world().player().position;
        const MotionVector currentFeet{float(current.x), float(current.y), float(current.z)};
        const BlockPos support{int(std::floor(current.x)), int(std::floor(current.y - 0.01)),
                               int(std::floor(current.z))};
        const auto currentAim = terrain.aim({eye.x, eye.y, eye.z}, target);
        if (!(support == target) && terrain.clear(currentFeet, false) && currentAim && currentAim->distance <= 4.5f) {
            return true;
        }
        const PathCost costs(context.blocks(), terrain, context.inventory(), context.world().player());
        std::optional<Position> best;
        double bestScore = std::numeric_limits<double>::max();
        for (const auto &[dx, dz] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
            for (int dy = -1; dy <= 1; ++dy) {
                const Position candidate{target.x + dx + 0.5, double(target.y + dy), target.z + dz + 0.5};
                const MotionVector position{float(candidate.x), float(candidate.y), float(candidate.z)};
                if (!terrain.safe(position, false)) {
                    continue;
                }
                PathChanges changes;
                bool clearable = true;
                for (const auto &block : terrain.blockers(position, false)) {
                    const auto name = terrain.blockName(block);
                    if (block == target || !name || failedBlocks_.count(block) ||
                        std::find(kProtectedBlocks.begin(), kProtectedBlocks.end(), *name) != kProtectedBlocks.end() ||
                        !costs.breaking(block, position, true, harvestPolicy(*name))) {
                        clearable = false;
                        break;
                    }
                    changes.push_back({block, false});
                }
                const auto aim = terrain.aim({position.x, position.y + kPlayerEyeHeight, position.z}, target, changes);
                if (!clearable || !terrain.clear(position, false, changes) || !terrain.supported(position, changes) ||
                    !aim || aim->distance > 4.5f) {
                    continue;
                }
                const double score = changes.size() * 10.0 + distanceSquared(candidate, center(target)) +
                                     distanceSquared(current, candidate) * 0.001;
                if (score < bestScore) {
                    best = candidate;
                    bestScore = score;
                }
            }
        }
        if (best && teleportTo(context, *best)) {
            vein_.push_front(target);
        } else {
            failedBlocks_[target] = Clock::now() + kRetryDelay;
            status(context, "No suitable teleport position beside this ore; trying another target.");
        }
        return false;
    }

    bool clearStandingSpace(ModuleContext &context) {
        NavigationWorld terrain(context.blocks());
        const auto current = feet(context);
        const MotionVector position{float(current.x), float(current.y), float(current.z)};
        auto blockers = terrain.blockers(position, false);
        if (blockers.empty()) {
            return false;
        }
        const auto eye = context.world().player().position;
        const BlockPos head{int(std::floor(eye.x)), int(std::floor(eye.y)), int(std::floor(eye.z))};
        std::stable_sort(blockers.begin(), blockers.end(), [&](const BlockPos &a, const BlockPos &b) {
            return (a == head) && !(b == head);
        });
        for (const auto &block : blockers) {
            const auto name = terrain.blockName(block);
            const auto aim = terrain.aim({eye.x, eye.y, eye.z}, block);
            if (!name || failedBlocks_.count(block) || !aim || aim->distance > 4.5f ||
                std::find(kProtectedBlocks.begin(), kProtectedBlocks.end(), *name) != kProtectedBlocks.end()) {
                continue;
            }
            queueBreak(context, block, harvestPolicy(*name), Stage::Clearing);
            return true;
        }
        if (escapePosition_) {
            const auto escape = *escapePosition_;
            teleportTo(context, escape);
        }
        nextActionAt_ = Clock::now() + std::chrono::milliseconds{250};
        status(context, "Headspace could not be cleared; retrying from another position.");
        return true;
    }

    void beginMining(ModuleContext &context, const BlockPos &target) {
        const auto lookup = context.blocks().blockAt(target.x, target.y, target.z);
        if (!lookup.found() || !lookup.state) {
            return;
        }
        const auto drop = dropFor(lookup.state->name);
        wantedDrops_.insert(drop);
        const auto policy = harvestPolicy(lookup.state->name);
        NavigationWorld terrain(context.blocks());
        const auto position = context.world().player().feetPosition();
        const PathCost costs(context.blocks(), terrain, context.inventory(), context.world().player());
        if (!costs.breaking(target, {position.x, position.y, position.z}, true, policy)) {
            vein_.push_back(target);
            nextActionAt_ = Clock::now() + std::chrono::seconds{2};
            status(context,
                   "Waiting for a suitable harvesting tool" +
                       std::string(policy == MiningToolPolicy::HarvestWithoutSilkTouch ? " without Silk Touch." : "."));
            return;
        }
        if (!hasInventoryRoom(context, drop)) {
            vein_.push_front(target);
            status(context, "Paused: make inventory space for " + drop + ".");
            nextActionAt_ = Clock::now() + std::chrono::seconds{1};
            return;
        }
        if (!miningPosition(context, target)) {
            return;
        }
        target_ = target;
        queueBreak(context, target, policy, Stage::Mining);
    }

    static bool hasInventoryRoom(ModuleContext &context, const std::string &drop) {
        for (int slot = 0; slot < Inventory::kInventorySize; ++slot) {
            const auto &item = context.inventory().item({ContainerKind::Inventory, slot});
            if (item.isAir() || (itemIdentifier(item) == drop && item.mCount < 64)) {
                return true;
            }
        }
        return false;
    }

    void queueBreak(ModuleContext &context, const BlockPos &block, MiningToolPolicy policy, Stage stage) {
        acknowledgement_ = std::make_shared<Acknowledgement>();
        std::weak_ptr<Acknowledgement> weak = acknowledgement_;
        interactionId_ = context.interactor().breakBlockOwned(
            block,
            [weak](InteractionResult result) {
                if (const auto acknowledgement = weak.lock()) {
                    acknowledgement->result = result;
                }
            },
            policy);
        activeBlock_ = block;
        stage_ = stage;
        interactionDeadline_ = Clock::now() + std::chrono::seconds{70};
    }

    void finishInteraction(ModuleContext &context) {
        const auto result = acknowledgement_->result;
        acknowledgement_.reset();
        if (!result) {
            context.interactor().cancelOwned(interactionId_);
        }
        interactionId_ = 0;
        if (result == InteractionResult::Done) {
            stage_ = stage_ == Stage::Mining ? Stage::Collecting : Stage::Idle;
            nextActionAt_ = Clock::now() + std::chrono::milliseconds{stage_ == Stage::Collecting ? 750 : 100};
        } else {
            failedBlocks_[activeBlock_] = Clock::now() + kRetryDelay;
            if (target_) {
                failedBlocks_[*target_] = Clock::now() + kRetryDelay;
            }
            if (stage_ == Stage::Clearing && escapePosition_) {
                teleportTo(context, *escapePosition_);
            }
            stage_ = Stage::Idle;
            nextActionAt_ = Clock::now() + std::chrono::milliseconds{250};
            status(context, "Break not confirmed; trying another approach.");
        }
        target_.reset();
    }

    bool beginPickup(ModuleContext &context) {
        if (!needsPickup()) {
            return false;
        }
        const Entity *nearest = nullptr;
        double bestDistance = double(radius_.value()) * radius_.value();
        const auto current = feet(context);
        for (const auto &[id, entity] : context.world().entities()) {
            if (entity.kind != EntityKind::Item || !wantedDrops_.count(entity.itemName) || failedItems_.count(id)) {
                continue;
            }
            const double distance = distanceSquared(current, {entity.position.x, entity.position.y, entity.position.z});
            if (distance < bestDistance) {
                nearest = &entity;
                bestDistance = distance;
            }
        }
        if (!nearest) {
            return false;
        }
        if (!hasInventoryRoom(context, nearest->itemName)) {
            status(context, "Paused: make inventory space for mining drops.");
            nextActionAt_ = Clock::now() + std::chrono::seconds{1};
            return true;
        }
        NavigationWorld terrain(context.blocks());
        Position dropPosition{nearest->position.x, nearest->position.y, nearest->position.z};
        const int x = static_cast<int>(std::floor(dropPosition.x));
        const int z = static_cast<int>(std::floor(dropPosition.z));
        for (int depth = 0; depth < 16; ++depth) {
            const BlockPos below{x, static_cast<int>(std::floor(nearest->position.y)) - depth, z};
            if (!terrain.known(below)) {
                break;
            }
            double landing = -std::numeric_limits<double>::max();
            for (const auto &box : terrain.boxes(below)) {
                if (box.minX <= dropPosition.x && box.maxX >= dropPosition.x && box.minZ <= dropPosition.z &&
                    box.maxZ >= dropPosition.z && box.maxY <= nearest->position.y + 0.25) {
                    landing = std::max(landing, double(box.maxY));
                }
            }
            if (landing != -std::numeric_limits<double>::max()) {
                dropPosition.y = landing;
                break;
            }
        }
        const int y = static_cast<int>(std::floor(dropPosition.y));
        std::optional<Position> goal;
        double nearestStand = std::numeric_limits<double>::max();
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                for (int dz = -1; dz <= 1; ++dz) {
                    const auto stand = context.teleporter().standPosition({x + dx, y + dy, z + dz});
                    if (!stand) {
                        continue;
                    }
                    const Position candidate{stand->x, stand->y - kPlayerEyeHeight, stand->z};
                    const MotionVector position{float(candidate.x), float(candidate.y), float(candidate.z)};
                    const double distance = distanceSquared(candidate, dropPosition);
                    if (terrain.safe(position, false) && distance <= 1.4 * 1.4 && distance < nearestStand) {
                        goal = candidate;
                        nearestStand = distance;
                    }
                }
            }
        }
        if (!goal) {
            for (const auto &[dx, dz] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
                const Position candidate{x + dx + 0.5, double(y), z + dz + 0.5};
                const MotionVector position{float(candidate.x), float(candidate.y), float(candidate.z)};
                if (!terrain.safe(position, false)) {
                    continue;
                }
                PathChanges changes;
                bool carveable = true;
                for (const auto &block : terrain.blockers(position, false)) {
                    const auto name = terrain.blockName(block);
                    if (!name || !terrain.breakable(block) ||
                        std::find(kProtectedBlocks.begin(), kProtectedBlocks.end(), *name) != kProtectedBlocks.end()) {
                        carveable = false;
                        break;
                    }
                    changes.push_back({block, false});
                }
                if (carveable && terrain.clear(position, false, changes) && terrain.supported(position, changes) &&
                    distanceSquared(candidate, dropPosition) <= 1.4 * 1.4) {
                    goal = candidate;
                    break;
                }
            }
        }
        if (!goal) {
            failedItems_[nearest->runtimeId] = Clock::now() + kRetryDelay;
            return false;
        }
        if (!teleportTo(context, *goal) && distanceSquared(feet(context), *goal) >= 0.04) {
            failedItems_[nearest->runtimeId] = Clock::now() + kRetryDelay;
            return false;
        }
        failedItems_[nearest->runtimeId] = Clock::now() + std::chrono::seconds{3};
        stage_ = Stage::Idle;
        nextActionAt_ = Clock::now() + std::chrono::milliseconds{std::max(1500, context.pingMs() * 2)};
        return true;
    }

    double searchLevel(double current) const {
        if (filter_.find("diamond") != std::string::npos || filter_.find("redstone") != std::string::npos) {
            return -53.0;
        }
        if (filter_.find("ancient_debris") != std::string::npos) {
            return 15.0;
        }
        if (filter_.find("coal") != std::string::npos || filter_.find("emerald") != std::string::npos) {
            return std::clamp(current, 32.0, 96.0);
        }
        return std::clamp(current, 0.0, 48.0);
    }

    void explore(ModuleContext &context) {
        const auto pickaxe = context.inventory().find([](const ItemStack &item) {
            return item.mCount > 0 && toolKindOf(itemIdentifier(item)) == ToolKind::Pickaxe;
        });
        if (!pickaxe) {
            status(context, "Waiting for a pickaxe to explore and dig.");
            nextActionAt_ = Clock::now() + std::chrono::seconds{2};
            return;
        }
        NavigationWorld terrain(context.blocks());
        const auto current = feet(context);
        const double step = std::clamp(double(radius_.value()) * 0.5, 4.0, 12.0);
        const double preferredY = searchLevel(current.y);
        std::optional<Position> best;
        double bestScore = std::numeric_limits<double>::max();
        constexpr std::array<std::pair<int, int>, 8> directions = {
            {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}}};
        for (size_t index = 0; index < directions.size(); ++index) {
            const auto [dx, dz] = directions[(index + explorationTurn_) % directions.size()];
            for (const double dy : {std::clamp(preferredY - current.y, -4.0, 4.0), 0.0}) {
                const Position candidate{std::floor(current.x + dx * step) + 0.5, std::floor(current.y + dy),
                                         std::floor(current.z + dz * step) + 0.5};
                const MotionVector position{float(candidate.x), float(candidate.y), float(candidate.z)};
                if (!terrain.safe(position, false)) {
                    continue;
                }
                PathChanges changes;
                bool carveable = true;
                for (const auto &block : terrain.blockers(position, false)) {
                    const auto name = terrain.blockName(block);
                    if (!name || !terrain.breakable(block) ||
                        std::find(kProtectedBlocks.begin(), kProtectedBlocks.end(), *name) != kProtectedBlocks.end()) {
                        carveable = false;
                        break;
                    }
                    changes.push_back({block, false});
                }
                if (!carveable || !terrain.clear(position, false, changes) || !terrain.supported(position, changes)) {
                    continue;
                }
                double score = index + std::abs(candidate.y - preferredY);
                for (const auto &visited : visited_) {
                    score += 100.0 / (1.0 + distanceSquared(candidate, visited));
                }
                if (score < bestScore) {
                    best = candidate;
                    bestScore = score;
                }
            }
        }
        ++explorationTurn_;
        if (!best) {
            status(context, "Waiting for a suitable teleport destination or more loaded terrain.");
            nextActionAt_ = Clock::now() + std::chrono::seconds{2};
            return;
        }
        visited_.push_back(current);
        visited_.push_back(*best);
        while (visited_.size() > 64) {
            visited_.pop_front();
        }
        if (teleportTo(context, *best)) {
            status(context, "Searching for more " + block_.value() + ".");
        } else {
            nextActionAt_ = Clock::now() + std::chrono::seconds{1};
        }
    }

    bool tickEating(ModuleContext &context) {
        const auto now = Clock::now();
        auto &inventory = context.inventory();
        if (eating_) {
            if (now < eatUntil_) {
                return true;
            }
            const auto &item = inventory.item({ContainerKind::Inventory, eatSlot_});
            if (itemIdentifier(item) == eatItem_ && item.mCount >= eatCount_) {
                auto release = releaseItemTransaction(eatSlot_, item, context.world().player().position);
                release.mActionType = 1;
                context.sendToServer(release);
            }
            inventory.equip(originalSlot_, true);
            context.automation().eating = false;
            eating_ = false;
            nextFoodAt_ = now + std::chrono::milliseconds{750};
            nextActionAt_ = nextFoodAt_;
            return true;
        }
        if (!autoEat_.value() || now < nextFoodAt_ || context.automation().eating) {
            return false;
        }
        const auto &player = context.world().player();
        const bool lowHealth = minHearts_.value() > 0.0 && player.health <= minHearts_.value() * 2.0;
        const bool hungry = player.hunger < 17.0f;
        if (!lowHealth && !hungry) {
            return false;
        }
        const auto food = inventory.find([&](const ItemStack &item) {
            const auto name = itemIdentifier(item);
            return item.mCount > 0 &&
                   ((lowHealth && !player.hasEffect(10) && goldenAppleItem(name)) || (hungry && foodItem(name)));
        });
        if (!food) {
            nextFoodAt_ = now + std::chrono::seconds{2};
            return false;
        }
        interrupt(context);
        if (inventory.pending()) {
            return true;
        }
        const int slot = food->slot;
        if (slot >= Inventory::kHotbarSize) {
            inventory.moveToHotbar(slot, inventory.emptyHotbarSlot().value_or(inventory.selectedSlot()));
            return true;
        }
        originalSlot_ = inventory.selectedSlot();
        inventory.equip(slot, true);
        const auto &item = inventory.item({ContainerKind::Inventory, slot});
        context.sendToServer(clickAirTransaction(slot, item, player.position));
        eating_ = true;
        context.automation().eating = true;
        eatSlot_ = slot;
        eatItem_ = itemIdentifier(item);
        eatCount_ = item.mCount;
        eatUntil_ = now + std::chrono::milliseconds{eatItem_ == "minecraft:dried_kelp" ? 900 : 1700};
        return true;
    }

    IntegerSetting &radius_;
    TextSetting &block_;
    ToggleSetting &autoEat_;
    DecimalSetting &minHearts_;
    IntegerSetting &count_;
    IntegerSetting &minVein_;
    ToggleSetting &pickup_;
    std::shared_ptr<Acknowledgement> acknowledgement_;
    uint64_t interactionId_ = 0;
    BlockPos activeBlock_{};
    Stage stage_ = Stage::Idle;
    std::string filter_;
    std::map<std::pair<int, int>, Column> columns_;
    std::set<BlockPos> ores_;
    std::deque<BlockPos> vein_;
    std::map<BlockPos, Clock::time_point> failedBlocks_;
    std::map<uint64_t, Clock::time_point> failedItems_;
    std::map<std::string, int> initialCounts_;
    std::set<std::string> wantedDrops_;
    std::deque<Position> visited_;
    std::optional<BlockPos> target_;
    std::optional<Position> escapePosition_;
    int collected_ = 0;
    int reportedCollected_ = 0;
    int dimension_ = 0;
    uint64_t playerId_ = 0;
    size_t explorationTurn_ = 0;
    bool silentStop_ = false;
    bool worldReset_ = false;
    bool eating_ = false;
    int eatSlot_ = 0;
    int originalSlot_ = 0;
    int eatCount_ = 0;
    std::string eatItem_;
    std::string lastStatus_;
    Clock::time_point nextStatusAt_{};
    Clock::time_point nextProgressAt_{};
    Clock::time_point nextScanAt_{};
    Clock::time_point nextActionAt_{};
    Clock::time_point nextFoodAt_{};
    Clock::time_point eatUntil_{};
    Clock::time_point interactionDeadline_{};
};

SOLAR_MODULE(AutoMine);

}
}
