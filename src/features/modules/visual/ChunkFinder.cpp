#include "solar/core/ChatStyle.h"
#include "solar/game/render/ChunkHighlight.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/TextPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
using ChunkKey = std::pair<int, int>;

constexpr std::chrono::seconds kRescanCooldown{2};
constexpr std::chrono::seconds kAlertWindow{60};
constexpr std::chrono::seconds kChunkAlertCooldown{45};
constexpr int kTrialChamberThreshold = 50;
constexpr size_t kAlertsPerCategory = 5;
constexpr int kKelpColumnHeight = 8;
constexpr int kSeaLevel = 62;
constexpr int kDeepslateMinimumY = 8;
constexpr int kLineDeepY = -8;
constexpr int kLineDeepLength = 20;
constexpr int kLineLength = 50;
constexpr int kColumnsPerDraw = 16;
constexpr float kSoundVolume = 1.4f;
constexpr float kSoundPitch = 1.4f;
const std::string kDeepslate = "minecraft:deepslate";
constexpr std::array<std::array<int, 3>, 6> kFaces = {{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
constexpr std::array<std::pair<int, int>, 4> kChestNeighbours = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

struct Counts {
    int deepslate = 0;
    int cobbledDeepslate = 0;
    int rotatedDeepslate = 0;
    int endStone = 0;
    int doubleChest = 0;
    int amethystCluster = 0;
    int kelpColumns = 0;
    int kelpSeaLevel = 0;
    int vines = 0;
    int caveVines = 0;
    int beeNests = 0;
    int trial = 0;
};

struct Verdict {
    std::vector<std::string> categories;
    std::string reasons;
    int total = 0;
};

bool isChest(const std::string &name) {
    return name == "minecraft:chest" || name == "minecraft:trapped_chest";
}

bool isCaveVine(const std::string &name) {
    return name == "minecraft:cave_vines" || name == "minecraft:cave_vines_body_with_berries" ||
           name == "minecraft:cave_vines_head_with_berries";
}

bool isBeeNest(const std::string &name) {
    return name == "minecraft:bee_nest" || name == "minecraft:beehive";
}

bool isTrial(const std::string &name) {
    return name == "minecraft:tuff_bricks" || name == "minecraft:waxed_copper_block" ||
           name == "minecraft:waxed_oxidized_copper";
}

bool isKelp(const std::string &name) {
    return name == "minecraft:kelp" || name == "minecraft:kelp_plant";
}

bool isVine(const std::string &name) {
    return name == "minecraft:vine" || name == "minecraft:weeping_vines" || name == "minecraft:twisting_vines";
}

bool isTracked(const std::string &name) {
    return isKelp(name) || isVine(name) || name == kDeepslate || name == "minecraft:cobbled_deepslate" ||
           name == "minecraft:end_stone" || name == "minecraft:amethyst_cluster" || isTrial(name) || isChest(name) ||
           isCaveVine(name) || isBeeNest(name);
}

bool isOpen(const std::string &name) {
    return name.empty() || name == "minecraft:air" || name == "minecraft:water" || name == "minecraft:lava" ||
           name == "minecraft:flowing_water" || name == "minecraft:flowing_lava";
}

bool rotated(const BlockState &state) {
    const Tag *axis = state.states.get("pillar_axis");
    return axis != nullptr && axis->getType() == Tag::Type::String && axis->asString() != "y";
}

class ChunkScan {
public:
    ChunkScan(const BlockWorld &blocks, int minimumY, int maximumY)
        : blocks_(blocks), minimumY_(minimumY), maximumY_(maximumY) {
    }

    Counts scan(int chunkX, int chunkZ) const {
        Counts counts;
        std::set<BlockPos> chests;
        std::map<std::pair<int, int>, std::pair<int, int>> kelp;
        const auto found = blocks_.findInColumn(chunkX, chunkZ, [](const BlockState &state) {
            return isTracked(state.name);
        });
        for (const auto &position : found) {
            const auto lookup = blocks_.blockAt(position.x, position.y, position.z);
            if (!lookup.found()) {
                continue;
            }
            const auto &name = lookup.state->name;
            if (isTrial(name)) {
                ++counts.trial;
            } else if (isKelp(name)) {
                auto entry = kelp.find({position.x, position.z});
                if (entry == kelp.end()) {
                    kelp.emplace(std::make_pair(position.x, position.z), std::make_pair(position.y, position.y));
                } else {
                    entry->second.first = std::min(entry->second.first, position.y);
                    entry->second.second = std::max(entry->second.second, position.y);
                }
            } else if (isChest(name)) {
                chests.insert(position);
            } else if (name == kDeepslate) {
                const bool turned = rotated(*lookup.state);
                if ((!turned && position.y <= kDeepslateMinimumY) || exposed(position)) {
                    continue;
                }
                if (turned) {
                    ++counts.rotatedDeepslate;
                } else if (!inLargeLine(position)) {
                    ++counts.deepslate;
                }
            } else if (name == "minecraft:cobbled_deepslate") {
                if (!exposed(position)) {
                    ++counts.cobbledDeepslate;
                }
            } else if (name == "minecraft:end_stone") {
                if (!exposed(position)) {
                    ++counts.endStone;
                }
            } else if (name == "minecraft:amethyst_cluster") {
                ++counts.amethystCluster;
            } else if (isVine(name)) {
                ++counts.vines;
            } else if (isCaveVine(name)) {
                ++counts.caveVines;
            } else if (isBeeNest(name)) {
                ++counts.beeNests;
            }
        }
        for (const auto &[column, extent] : kelp) {
            if (extent.second - extent.first + 1 < kKelpColumnHeight) {
                continue;
            }
            ++counts.kelpColumns;
            if (extent.second == kSeaLevel) {
                ++counts.kelpSeaLevel;
            }
        }
        std::set<BlockPos> counted;
        for (const auto &chest : chests) {
            if (counted.count(chest) != 0) {
                continue;
            }
            for (const auto &[dx, dz] : kChestNeighbours) {
                const BlockPos neighbour{chest.x + dx, chest.y, chest.z + dz};
                if (chests.count(neighbour) != 0 && counted.count(neighbour) == 0) {
                    ++counts.doubleChest;
                    counted.insert(chest);
                    counted.insert(neighbour);
                    break;
                }
            }
        }
        return counts;
    }

private:
    bool exposed(const BlockPos &position) const {
        for (const auto &face : kFaces) {
            const int y = position.y + face[1];
            if (y < minimumY_ || y > maximumY_) {
                return true;
            }
            const auto lookup = blocks_.blockAt(position.x + face[0], y, position.z + face[2]);
            if (lookup.found() && isOpen(lookup.state->name)) {
                return true;
            }
        }
        return false;
    }

    bool normalDeepslate(const BlockPos &position) const {
        const auto lookup = blocks_.blockAt(position.x, position.y, position.z);
        return lookup.found() && lookup.state->name == kDeepslate && !rotated(*lookup.state);
    }

    int run(const BlockPos &position, int limit, const std::array<int, 3> &step) const {
        int length = 0;
        BlockPos current = position;
        for (int index = 1; index < limit; ++index) {
            current = {current.x + step[0], current.y + step[1], current.z + step[2]};
            if (!normalDeepslate(current)) {
                return length;
            }
            ++length;
        }
        return length;
    }

    bool lineLongEnough(const BlockPos &position, int limit, const std::array<int, 3> &forward) const {
        if (limit <= 1) {
            return true;
        }
        const int ahead = run(position, limit, forward);
        if (limit <= ahead + 1) {
            return true;
        }
        return limit <= ahead + run(position, limit, {-forward[0], -forward[1], -forward[2]}) + 1;
    }

    bool inLargeLine(const BlockPos &position) const {
        const int limit = position.y <= kLineDeepY ? kLineDeepLength : kLineLength;
        return lineLongEnough(position, limit, {1, 0, 0}) || lineLongEnough(position, limit, {0, 0, 1}) ||
               (position.y > 0 && lineLongEnough(position, limit, {0, 1, 0}));
    }

    const BlockWorld &blocks_;
    int minimumY_;
    int maximumY_;
};

class ChunkFinder final : public Module {
public:
    ChunkFinder()
        : Module({"chunk_finder", "ChunkFinder", ModuleCategory::Visual,
                  "Scans loaded chunks for suspicious block patterns left by X-Ray users.", false, {"cf"}}),
          deepslate_(toggle("deepslate", "Detect Deepslate (only above Y>8)", true)),
          cobbledDeepslate_(toggle("cobbled_deepslate", "Detect Cobbled Deepslate", true)),
          rotatedDeepslate_(toggle("rotated_deepslate", "Detect Rotated Deepslate", true)),
          endStone_(toggle("end_stone", "Detect End Stone (disabled in The End)", true)),
          doubleChest_(toggle("double_chest", "Detect Double Chests", true)),
          amethystCluster_(toggle("amethyst_cluster", "Detect Amethyst Clusters (fully grown)", true)),
          kelp_(toggle("kelp", "Detect Kelp", true)), vines_(toggle("vines", "Detect Vines", true)),
          caveVines_(toggle("cave_vines", "Detect Cave Vines", true)),
          beeNests_(toggle("bee_nests", "Detect Bee Nests / Beehives", true)),
          highlightColor_(choice("highlight_color", "Highlight Color", {"Green", "Blue", "Red", "Purple", "Orange"},
                                 "Green")),
          alpha_(integer("alpha", "Highlight Visibility", 7, 1, kChunkHighlightAlphaMaximum)),
          soundAlerts_(toggle("sound_alerts", "Sound Alerts", true)),
          notificationMode_(choice("notification_mode", "Notification Mode", {"Chat", "Toast", "Both"}, "Both")) {
        setForm(chat::gray() + "ChunkFinder scans loaded chunks for suspicious block patterns left by X-Ray users.",
                false);
    }

    void onEnable(ModuleContext &) override {
        reset();
    }

    void onDisable(ModuleContext &context) override {
        reset();
        tip(context, " ");
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto &player = context.world().player();
        if (dimension_ != player.dimensionId) {
            reset();
            dimension_ = player.dimensionId;
        }
        if (analyze(context, player.dimensionId)) {
            updateTip(context);
        }
        const auto color = chunkHighlightColor(highlightColor_.value(), alpha_.value());
        for (const auto &[chunk, verdict] : flagged_) {
            drawChunkHighlight(canvas, std::to_string(chunk.first) + ":" + std::to_string(chunk.second), chunk.first,
                               chunk.second, color);
        }
    }

private:
    struct Scanned {
        uint64_t revision = 0;
        Clock::time_point at;
    };

    void reset() {
        flagged_.clear();
        notified_.clear();
        alerted_.clear();
        scanned_.clear();
        recentAlerts_.clear();
        dimension_ = INT_MIN;
    }

    bool analyze(ModuleContext &context, int dimension) {
        const auto &blocks = context.blocks();
        const auto now = Clock::now();
        std::map<ChunkKey, uint64_t> loaded;
        blocks.forEachColumn([&loaded](int chunkX, int chunkZ, uint64_t revision) {
            loaded.emplace(ChunkKey{chunkX, chunkZ}, revision);
        });
        bool changed = false;
        for (auto entry = flagged_.begin(); entry != flagged_.end();) {
            if (loaded.count(entry->first) != 0) {
                ++entry;
                continue;
            }
            notified_.erase(entry->first);
            entry = flagged_.erase(entry);
            changed = true;
        }
        for (auto entry = scanned_.begin(); entry != scanned_.end();) {
            entry = loaded.count(entry->first) == 0 ? scanned_.erase(entry) : std::next(entry);
        }
        for (auto entry = alerted_.begin(); entry != alerted_.end();) {
            entry = loaded.count(entry->first) == 0 ? alerted_.erase(entry) : std::next(entry);
        }
        const auto range = blocks.heightRange(dimension);
        const ChunkScan scan(blocks, range.minimumY(), range.maximumY());
        int budget = kColumnsPerDraw;
        for (const auto &[chunk, revision] : loaded) {
            if (budget == 0) {
                break;
            }
            auto &state = scanned_[chunk];
            if (state.revision == revision || now - state.at < kRescanCooldown) {
                continue;
            }
            state.revision = revision;
            state.at = now;
            --budget;
            apply(context, chunk, dimension, scan.scan(chunk.first, chunk.second));
            changed = true;
        }
        return changed;
    }

    Verdict judge(int dimension, const Counts &counts) const {
        Verdict verdict;
        const auto add = [&verdict](const std::string &category, const std::string &detail, int amount) {
            verdict.categories.push_back(category);
            verdict.reasons += (verdict.reasons.empty() ? "" : ", ") + category + "[" + detail + "]";
            verdict.total += amount;
        };
        if (deepslate_.value() && counts.deepslate > 0) {
            add("Deepslate", std::to_string(counts.deepslate), counts.deepslate);
        }
        if (cobbledDeepslate_.value() && counts.cobbledDeepslate >= 4) {
            add("CobbledDeepslate", std::to_string(counts.cobbledDeepslate), counts.cobbledDeepslate);
        }
        if (rotatedDeepslate_.value() && counts.rotatedDeepslate >= 3) {
            add("RotatedDeepslate", std::to_string(counts.rotatedDeepslate), counts.rotatedDeepslate);
        }
        if (endStone_.value() && counts.endStone >= 2 && dimension != 2) {
            add("EndStone", std::to_string(counts.endStone), counts.endStone);
        }
        if (doubleChest_.value() && counts.doubleChest > 0) {
            add("DoubleChest", std::to_string(counts.doubleChest), counts.doubleChest);
        }
        if (amethystCluster_.value() && counts.amethystCluster > 0) {
            add("AmethystClusters", std::to_string(counts.amethystCluster), counts.amethystCluster);
        }
        if (kelp_.value() && counts.kelpColumns >= 10 &&
            static_cast<double>(counts.kelpSeaLevel) / counts.kelpColumns >= 0.6) {
            add("Kelp", std::to_string(counts.kelpSeaLevel) + "/" + std::to_string(counts.kelpColumns),
                counts.kelpColumns);
        }
        if (vines_.value() && counts.vines > 0) {
            add("Vines", std::to_string(counts.vines), counts.vines);
        }
        if (caveVines_.value() && counts.caveVines > 0) {
            add("CaveVines", std::to_string(counts.caveVines), counts.caveVines);
        }
        if (beeNests_.value() && counts.beeNests > 0) {
            add("BeeNests", std::to_string(counts.beeNests), counts.beeNests);
        }
        return verdict;
    }

    void apply(ModuleContext &context, const ChunkKey &chunk, int dimension, const Counts &counts) {
        if (counts.trial >= kTrialChamberThreshold) {
            flagged_.erase(chunk);
            notified_.erase(chunk);
            alerted_.erase(chunk);
            return;
        }
        auto verdict = judge(dimension, counts);
        if (verdict.reasons.empty()) {
            flagged_.erase(chunk);
            notified_.erase(chunk);
            return;
        }
        if (notified_.count(chunk) == 0 && notify(context, chunk, verdict)) {
            notified_.insert(chunk);
        }
        flagged_[chunk] = std::move(verdict);
    }

    bool notify(ModuleContext &context, const ChunkKey &chunk, const Verdict &verdict) {
        const auto now = Clock::now();
        for (auto entry = recentAlerts_.begin(); entry != recentAlerts_.end();) {
            auto &times = entry->second;
            while (!times.empty() && now - times.front() >= kAlertWindow) {
                times.pop_front();
            }
            entry = times.empty() ? recentAlerts_.erase(entry) : std::next(entry);
        }
        const bool allowed = std::any_of(verdict.categories.begin(), verdict.categories.end(),
                                         [this](const std::string &category) {
                                             const auto found = recentAlerts_.find(category);
                                             return found == recentAlerts_.end() ||
                                                    found->second.size() < kAlertsPerCategory;
                                         });
        if (!allowed) {
            return false;
        }
        const auto last = alerted_.find(chunk);
        if (last != alerted_.end() && now - last->second < kChunkAlertCooldown) {
            return false;
        }
        const auto blockX = std::to_string(chunk.first * 16);
        const auto blockZ = std::to_string(chunk.second * 16);
        const auto &mode = notificationMode_.value();
        if (mode != "Toast") {
            context.message(chat::code('6') + "ChunkFinder: " + chat::code('a') +
                            trf(context, "Suspicious chunk at {0}",
                                {chat::code('6') + "[" + blockX + ", " + blockZ + "]" + chat::code('a')}) +
                            " - " + verdict.reasons);
        }
        if (mode != "Chat") {
            TextPacket toast;
            toast.mType = TextPacket::Type::Tip;
            toast.mNeedsTranslation = false;
            toast.mSourceName = "ChunkFinder";
            toast.mMessage = trf(context, "Suspicious chunk {0}", {"[" + blockX + ", " + blockZ + "]"});
            context.sendToPlayer(toast);
        }
        if (soundAlerts_.value()) {
            PlaySoundPacket sound;
            sound.mSound = "random.orb";
            sound.mPosition = context.world().player().position;
            sound.mVolume = kSoundVolume;
            sound.mPitch = kSoundPitch;
            context.sendToPlayer(sound);
        }
        for (const auto &category : verdict.categories) {
            recentAlerts_[category].push_back(now);
        }
        alerted_[chunk] = now;
        return true;
    }

    void updateTip(ModuleContext &context) {
        if (flagged_.empty()) {
            tip(context, " ");
            return;
        }
        int blocks = 0;
        for (const auto &[chunk, verdict] : flagged_) {
            blocks += verdict.total;
        }
        tip(context, chat::code('6') + "ChunkFinder " + chat::code('7') +
                         trf(context, "Chunks: {0} Blocks: {1}",
                             {std::to_string(flagged_.size()), std::to_string(blocks)}));
    }

    static void tip(ModuleContext &context, const std::string &text) {
        TextPacket packet;
        packet.mType = TextPacket::Type::Tip;
        packet.mNeedsTranslation = false;
        packet.mMessage = text;
        context.sendToPlayer(packet);
    }

    ToggleSetting &deepslate_;
    ToggleSetting &cobbledDeepslate_;
    ToggleSetting &rotatedDeepslate_;
    ToggleSetting &endStone_;
    ToggleSetting &doubleChest_;
    ToggleSetting &amethystCluster_;
    ToggleSetting &kelp_;
    ToggleSetting &vines_;
    ToggleSetting &caveVines_;
    ToggleSetting &beeNests_;
    ChoiceSetting &highlightColor_;
    IntegerSetting &alpha_;
    ToggleSetting &soundAlerts_;
    ChoiceSetting &notificationMode_;
    int dimension_ = INT_MIN;
    std::map<ChunkKey, Verdict> flagged_;
    std::set<ChunkKey> notified_;
    std::map<ChunkKey, Clock::time_point> alerted_;
    std::map<ChunkKey, Scanned> scanned_;
    std::map<std::string, std::deque<Clock::time_point>> recentAlerts_;
};

SOLAR_MODULE(ChunkFinder);

}
}
