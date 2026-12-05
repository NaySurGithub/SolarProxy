#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/BlockPicker.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"
#include "solar/interface/module/XraySelection.h"
#include "solar/network/session/XrayBlocks.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"

#include <algorithm>
#include <chrono>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace solar {
namespace {

using ChunkKey = std::pair<int, int>;

constexpr int kMaximumRadius = 512;
constexpr int kColumnsPerTick = 16;
constexpr int kBlockUpdateCost = 8;
constexpr size_t kMaximumEspEntries = 256;
constexpr float kEspDistance = 96.0f;
constexpr int kEspRefreshTicks = 10;
constexpr size_t kEspChangesPerTick = 64;
constexpr const char *kEspIdentifier = "solar:xray_box";
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
constexpr uint64_t kEspIdBase = uint64_t{1} << 47;

using BlockKey = std::tuple<int, int, int>;

constexpr auto kWorldWarmUp = std::chrono::seconds(5);

EntityDataEntry dataEntry(int32_t id, EntityDataFormat format) {
    EntityDataEntry data;
    data.mId = id;
    data.mFormat = format;
    return data;
}
const std::string kClassic = "Classic";

constexpr std::array<const char *, kXrayBlockCount> kMaskFallbacks = {
    "minecraft:light_gray_stained_glass", "minecraft:lime_stained_glass",   "minecraft:brown_stained_glass",
    "minecraft:gray_stained_glass",       "minecraft:cyan_stained_glass",   "minecraft:white_stained_glass",
    "minecraft:yellow_stained_glass",     "minecraft:orange_stained_glass", "minecraft:glass"};

bool contains(const std::string &value, const char *part) {
    return value.find(part) != std::string::npos;
}

std::string trimmed(const std::string &name) {
    const std::string prefix = "minecraft:";
    return name.compare(0, prefix.size(), prefix) == 0 ? name.substr(prefix.size()) : name;
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool preservesShape(const std::string &name) {
    static const char *const kParts[] = {
        "water",       "lava",        "portal",        "fire",        "slab",           "stairs",
        "fence",       "wall",        "door",          "trapdoor",    "button",         "pressure_plate",
        "carpet",      "rail",        "torch",         "lantern",     "candle",         "ladder",
        "vine",        "roots",       "flower",        "sapling",     "mushroom",       "fern",
        "crop",        "wheat",       "potatoes",      "carrots",     "beetroot",       "sugar_cane",
        "bamboo",      "kelp",        "seagrass",      "coral_fan",   "sign",           "banner",
        "skull",       "head",        "bed",           "chest",       "hopper",         "cauldron",
        "anvil",       "brewing_stand", "enchanting_table", "lectern", "grindstone",    "stonecutter",
        "scaffolding", "chain",       "end_rod",       "lightning_rod", "pointed_dripstone", "amethyst_cluster",
        "web",         "snow_layer",  "powder_snow",   "cake",        "flower_pot",     "cocoa"};
    const auto value = trimmed(name);
    if (value == "air" || value == "barrier" || value == "structure_void" || value == "moving_block") {
        return true;
    }
    for (const auto *part : kParts) {
        if (contains(value, part)) {
            return true;
        }
    }
    return false;
}

size_t maskIndex(const std::string &name) {
    const auto value = trimmed(name);
    if (contains(value, "deepslate")) {
        return 4;
    }
    if (contains(value, "calcite")) {
        return 5;
    }
    if (contains(value, "grass") || contains(value, "moss")) {
        return 1;
    }
    if (contains(value, "dirt") || contains(value, "mud") || contains(value, "clay")) {
        return 2;
    }
    if (contains(value, "gravel")) {
        return 3;
    }
    if (contains(value, "sand")) {
        return 6;
    }
    if (contains(value, "wood") || contains(value, "log") || contains(value, "planks") || contains(value, "stem") ||
        contains(value, "hyphae")) {
        return 7;
    }
    if (contains(value, "stone") || contains(value, "tuff") || contains(value, "basalt") ||
        contains(value, "netherrack") || contains(value, "prismarine")) {
        return 0;
    }
    return 8;
}

class Xray final : public Module {
public:
    Xray()
        : Module({"xray", "Xray", ModuleCategory::Visual, "Hides ordinary terrain so ores and bases stand out."}),
          mode_(choice("mode", "Mode", {"Custom Blocks", kClassic}, "Custom Blocks")),
          radius_(integer("radius", "Radius (blocks, 0 = unlimited)", 0, 0, kMaximumRadius)),
          ores_(toggle("ores", "Ores", true)), bases_(toggle("bases", "Bases", false)),
          water_(toggle("water", "Water", false)), lava_(toggle("lava", "Lava", false)),
          esp_(toggle("esp", "Show ESP", true)), custom_(text("custom_blocks", "Custom Blocks", "", 2048)),
          excluded_(text("excluded_blocks", "Excluded Blocks", "", 2048)),
          colors_(text("esp_colors", "ESP Colors", "", 4096)) {
        setArrayInfo({"mode"});
        setUsages({"add <block>", "picker"});
        custom_.hideFromForm();
        excluded_.hideFromForm();
        colors_.hideFromForm();
        addFormAction("picker", "Open Block Picker");
        setForm(chat::code('6') + "Xray hides full collision blocks while preserving their collision.", false);
        esp_.setHint("Highlights selected xray blocks through walls");
        onServerPacket<LevelChunkPacket>([this](LevelChunkPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (!active_ || packet.mRequestSubChunks || !chunkInRadius(context, packet.mChunkX, packet.mChunkZ)) {
                return;
            }
            auto masked = context.blocks().encodeLevelChunk(packet.mChunkX, packet.mChunkZ, mapper(context));
            if (!masked) {
                return;
            }
            packet = std::move(*masked);
            masked_.insert({packet.mChunkX, packet.mChunkZ});
            event.markModified();
        });
        onServerPacket<SubChunkPacket>([this](SubChunkPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (!active_ || packet.mCacheEnabled) {
                return;
            }
            const auto map = mapper(context);
            for (auto &entry : packet.mSubChunks) {
                const int chunkX = packet.mCenterPosition.x + entry.mPosition.x;
                const int chunkZ = packet.mCenterPosition.z + entry.mPosition.z;
                if (entry.mResult != SubChunkRequestResult::Success || !entry.mHasData || entry.mData.empty() ||
                    !chunkInRadius(context, chunkX, chunkZ)) {
                    continue;
                }
                SubChunk section;
                std::optional<int> index;
                size_t consumed = 0;
                if (!SubChunk::decode(reinterpret_cast<const uint8_t *>(entry.mData.data()), entry.mData.size(),
                                      context.blocks().palette(), section, index, consumed)) {
                    continue;
                }
                const int y = index.value_or(packet.mCenterPosition.y + entry.mPosition.y);
                entry.mData = section.encode(y, airId_, map) + entry.mData.substr(consumed);
                masked_.insert({chunkX, chunkZ});
                event.markModified();
            }
        });
        onServerPacket<UpdateBlockPacket>([this](UpdateBlockPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (!active_ || packet.mDataLayer != 0 ||
                !blockInRadius(context, packet.mBlockPosition.x, packet.mBlockPosition.z)) {
                return;
            }
            packet.mRuntimeId = mapped(context, packet.mRuntimeId).first;
            event.markModified();
        });
        onServerPacket<UpdateSubChunkBlocksPacket>([this](UpdateSubChunkBlocksPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (!active_) {
                return;
            }
            for (auto &entry : packet.mStandardBlocks) {
                if (blockInRadius(context, entry.mPosition.x, entry.mPosition.z)) {
                    entry.mRuntimeId = mapped(context, entry.mRuntimeId).first;
                    event.markModified();
                }
            }
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) {
            forgetWorld();
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) {
            forgetWorld();
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &) {
            sneaking_ = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::Sneaking)) ||
                        packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::SneakDown));
        });
    }

    void onEnable(ModuleContext &context) override {
        sneaking_ = false;
        signature_ = signature();
        refreshPalette(context);
        active_ = !classic();
        if (active_) {
            queueRadius(context);
        }
    }

    void onDisable(ModuleContext &context) override {
        active_ = false;
        pending_.clear();
        const std::vector<ChunkKey> masked(masked_.begin(), masked_.end());
        for (const auto &chunk : masked) {
            resend(context, chunk, false);
        }
        masked_.clear();
        espColumns_.clear();
        clearBoxes(context);
    }

    void onTick(ModuleContext &context) override {
        if (warmUntil_) {
            if (std::chrono::steady_clock::now() < *warmUntil_) {
                return;
            }
            warmUntil_.reset();
            signature_ = signature();
            refreshPalette(context);
            active_ = !classic() || sneaking_;
            if (active_) {
                queueRadius(context);
            }
        }
        if (const auto current = signature(); current != signature_) {
            signature_ = current;
            reconfigure(context);
        }
        if (classic() && sneaking_ != active_) {
            active_ = sneaking_;
            pending_.clear();
            if (active_) {
                queueRadius(context);
            } else {
                queueUnmaskAll();
            }
        }
        if (colors_.value() != colorsText_) {
            colorsText_ = colors_.value();
            selection_.colors = xray::parseColors(colorsText_);
            espTicks_ = kEspRefreshTicks;
        }
        followRadius(context);
        updateEsp(context);
        for (int budget = 0; budget < kColumnsPerTick && !pending_.empty();) {
            const auto [chunk, mask] = pending_.front();
            pending_.pop_front();
            if (mask && !active_) {
                continue;
            }
            budget += resend(context, chunk, mask);
        }
    }

    void onAction(ModuleContext &context, const std::string &key) override {
        if (key == "picker") {
            if (auto *host = context.moduleHost()) {
                openBlockPicker(context, *host);
            }
        }
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (!arguments.empty() && lower(arguments.front()) == "picker") {
            if (auto *host = context.moduleHost()) {
                openBlockPicker(context, *host);
            }
            return true;
        }
        if (arguments.empty() || lower(arguments.front()) != "add") {
            return false;
        }
        if (arguments.size() < 2) {
            context.message(chat::red() + tr(context, "Usage: .xray add <block>"));
            return true;
        }
        const auto name = xray::normaliseBlock(arguments[1]);
        bool known = false;
        context.blocks().palette().forEachState([&known, &name](uint32_t, const BlockState &state) {
            known = known || xray::normaliseBlock(state.name) == name;
        });
        if (!known) {
            context.message(chat::red() + "Xray: " + tr(context, "unknown block"));
            return true;
        }
        auto names = xray::splitBlocks(custom_.value());
        if (std::find(names.begin(), names.end(), name) != names.end()) {
            context.message(chat::red() + "Xray: " + tr(context, "block is already in Xray"));
            return true;
        }
        names.push_back(name);
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, custom_, xray::joinBlocks(names));
        }
        context.message(chat::green() + trf(context, "Added {0} to Xray.", {name}));
        return true;
    }

private:
    void updateEsp(ModuleContext &context) {
        if (!esp_.value()) {
            clearBoxes(context);
            return;
        }
        if (++espTicks_ >= kEspRefreshTicks) {
            espTicks_ = 0;
            wanted_ = nearestEspBlocks(context);
        }
        size_t changes = 0;
        for (auto box = boxes_.begin(); box != boxes_.end() && changes < kEspChangesPerTick;) {
            if (wanted_.count(box->first) != 0) {
                ++box;
                continue;
            }
            removeBox(context, box->second.runtimeId);
            box = boxes_.erase(box);
            ++changes;
        }
        for (const auto &[key, color] : wanted_) {
            if (changes >= kEspChangesPerTick) {
                break;
            }
            const auto found = boxes_.find(key);
            if (found != boxes_.end() && found->second.color == color) {
                continue;
            }
            if (found != boxes_.end()) {
                removeBox(context, found->second.runtimeId);
            }
            const uint64_t runtimeId = kEspIdBase | ++espSerial_;
            spawnBox(context, runtimeId, key, color);
            boxes_[key] = {runtimeId, color};
            ++changes;
        }
    }

    std::map<BlockKey, uint32_t> nearestEspBlocks(ModuleContext &context) {
        refreshEsp(context);
        const auto &player = context.world().player();
        std::vector<std::pair<float, std::pair<BlockKey, uint32_t>>> candidates;
        const float limit = kEspDistance * kEspDistance;
        for (const auto &[chunk, column] : espColumns_) {
            for (const auto &[position, name] : column.blocks) {
                const float dx = position.x + 0.5f - player.position.x;
                const float dy = position.y + 0.5f - player.position.y;
                const float dz = position.z + 0.5f - player.position.z;
                const float distance = dx * dx + dy * dy + dz * dz;
                if (distance <= limit) {
                    candidates.push_back(
                        {distance, {BlockKey{position.x, position.y, position.z}, espColor(name)}});
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
        if (candidates.size() > kMaximumEspEntries) {
            candidates.resize(kMaximumEspEntries);
        }
        std::map<BlockKey, uint32_t> result;
        for (const auto &[distance, entry] : candidates) {
            result.insert(entry);
        }
        return result;
    }

    static void spawnBox(ModuleContext &context, uint64_t runtimeId, const BlockKey &block, uint32_t color) {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(runtimeId);
        actor.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        actor.mIdentifier = kEspIdentifier;
        actor.mPosition = {static_cast<float>(std::get<0>(block)) + 0.5f, static_cast<float>(std::get<1>(block)),
                           static_cast<float>(std::get<2>(block)) + 0.5f};
        auto flags = dataEntry(kEntityFlagsKey, EntityDataFormat::Long);
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        auto flagsTwo = dataEntry(kEntityFlagsTwoKey, EntityDataFormat::Long);
        flagsTwo.mLongValue = 0;
        auto variant = dataEntry(kEntityVariantKey, EntityDataFormat::Int);
        variant.mIntValue = static_cast<int32_t>(color);
        auto scale = dataEntry(kEntityScaleKey, EntityDataFormat::Float);
        scale.mFloatValue = 1.0f;
        auto width = dataEntry(kEntityWidthKey, EntityDataFormat::Float);
        width.mFloatValue = 0.0f;
        auto height = dataEntry(kEntityHeightKey, EntityDataFormat::Float);
        height.mFloatValue = 0.0f;
        actor.mMetadata.mEntries = {flags, flagsTwo, variant, scale, width, height};
        context.sendToPlayer(actor);
    }

    static void removeBox(ModuleContext &context, uint64_t runtimeId) {
        RemoveActorPacket remove;
        remove.mUniqueActorId = static_cast<int64_t>(runtimeId);
        context.sendToPlayer(remove);
    }

    void clearBoxes(ModuleContext &context) {
        for (const auto &[key, box] : boxes_) {
            removeBox(context, box.runtimeId);
        }
        boxes_.clear();
        wanted_.clear();
        espTicks_ = kEspRefreshTicks;
    }

    struct EspBox {
        uint64_t runtimeId = 0;
        uint32_t color = 0;
    };

    struct EspColumn {
        uint64_t revision = 0;
        std::vector<std::pair<BlockPos, std::string>> blocks;
    };

    bool classic() const {
        return mode_.value() == kClassic;
    }

    std::string signature() const {
        return mode_.value() + "|" + std::to_string(radius_.value()) + "|" + std::to_string(ores_.value()) +
               std::to_string(bases_.value()) + std::to_string(water_.value()) + std::to_string(lava_.value()) + "|" +
               custom_.value() + "|" + excluded_.value();
    }

    bool configured(const std::string &name) const {
        return selection_.configured(name);
    }

    uint32_t espColor(const std::string &name) const {
        return selection_.color(name);
    }

    void ensurePalette(ModuleContext &context) {
        if (paletteStale_) {
            refreshPalette(context);
        }
    }

    void refreshPalette(ModuleContext &context) {
        paletteStale_ = false;
        const auto custom = xray::splitBlocks(custom_.value());
        const auto excluded = xray::splitBlocks(excluded_.value());
        selection_.ores = ores_.value();
        selection_.bases = bases_.value();
        selection_.water = water_.value();
        selection_.lava = lava_.value();
        selection_.custom = std::set<std::string>(custom.begin(), custom.end());
        selection_.excluded = std::set<std::string>(excluded.begin(), excluded.end());
        colorsText_ = colors_.value();
        selection_.colors = xray::parseColors(colorsText_);
        const auto &blocks = context.blocks();
        airId_ = blocks.airNetworkId();
        std::unordered_map<std::string, uint32_t> byName;
        blocks.palette().forEachState([&byName](uint32_t networkId, const BlockState &state) {
            byName.emplace(state.name, networkId);
        });
        for (size_t index = 0; index < kXrayBlockCount; ++index) {
            auto found = byName.find(kXrayBlockIdentifiers[index]);
            if (found == byName.end()) {
                found = byName.find(kMaskFallbacks[index]);
            }
            masks_[index] = found == byName.end() ? std::nullopt : std::optional<uint32_t>(found->second);
        }
        const auto barrier = byName.find("minecraft:barrier");
        barrierId_ = barrier == byName.end() ? std::nullopt : std::optional<uint32_t>(barrier->second);
        mappings_.clear();
    }

    std::pair<uint32_t, bool> mapped(ModuleContext &context, uint32_t networkId) {
        ensurePalette(context);
        const auto cached = mappings_.find(networkId);
        if (cached != mappings_.end()) {
            return cached->second;
        }
        std::pair<uint32_t, bool> result{networkId, false};
        if (const auto *state = context.blocks().palette().state(networkId)) {
            if (configured(state->name)) {
                result.second = true;
            } else if (!preservesShape(state->name)) {
                const auto replacement = classic() ? barrierId_ : masks_[maskIndex(state->name)];
                result.first = replacement.value_or(networkId);
            }
        }
        mappings_.emplace(networkId, result);
        return result;
    }

    NetworkIdMapper mapper(ModuleContext &context) {
        ensurePalette(context);
        return [this, &context](uint32_t networkId) {
            return mapped(context, networkId).first;
        };
    }

    int radius() const {
        return std::clamp(radius_.value(), 0, kMaximumRadius);
    }

    bool chunkInRadius(ModuleContext &context, int chunkX, int chunkZ) const {
        if (radius() == 0) {
            return true;
        }
        const auto &position = context.world().player().position;
        const float minX = chunkX * 16.0f;
        const float minZ = chunkZ * 16.0f;
        const float dx = position.x < minX ? minX - position.x : std::max(0.0f, position.x - (minX + 16.0f));
        const float dz = position.z < minZ ? minZ - position.z : std::max(0.0f, position.z - (minZ + 16.0f));
        return dx * dx + dz * dz <= static_cast<float>(radius()) * static_cast<float>(radius());
    }

    bool blockInRadius(ModuleContext &context, int x, int z) const {
        if (radius() == 0) {
            return true;
        }
        const auto &position = context.world().player().position;
        const float dx = x + 0.5f - position.x;
        const float dz = z + 0.5f - position.z;
        return dx * dx + dz * dz <= static_cast<float>(radius()) * static_cast<float>(radius());
    }

    int resend(ModuleContext &context, const ChunkKey &chunk, bool mask) {
        const auto &blocks = context.blocks();
        const NetworkIdMapper map = mask ? mapper(context) : NetworkIdMapper{};
        int cost = 1;
        if (auto level = blocks.encodeLevelChunk(chunk.first, chunk.second, map)) {
            context.sendToPlayer(*level);
        } else {
            const auto updates = blocks.encodeChangedBlocks(chunk.first, chunk.second, mapper(context), mask);
            for (const auto &update : updates) {
                context.sendToPlayer(update);
            }
            cost = kBlockUpdateCost;
            if (updates.empty() && !blocks.isLoaded(chunk.first * 16, 0, chunk.second * 16)) {
                masked_.erase(chunk);
                return cost;
            }
        }
        if (mask) {
            masked_.insert(chunk);
        } else {
            masked_.erase(chunk);
        }
        return cost;
    }

    std::vector<ChunkKey> loadedByDistance(ModuleContext &context) const {
        const auto &position = context.world().player().position;
        const int centerX = static_cast<int>(std::floor(position.x)) >> 4;
        const int centerZ = static_cast<int>(std::floor(position.z)) >> 4;
        std::vector<std::pair<int, ChunkKey>> loaded;
        context.blocks().forEachColumn([&](int chunkX, int chunkZ, uint64_t) {
            const int dx = chunkX - centerX;
            const int dz = chunkZ - centerZ;
            loaded.push_back({dx * dx + dz * dz, {chunkX, chunkZ}});
        });
        std::sort(loaded.begin(), loaded.end());
        std::vector<ChunkKey> result;
        result.reserve(loaded.size());
        for (const auto &entry : loaded) {
            result.push_back(entry.second);
        }
        return result;
    }

    void queueRadius(ModuleContext &context) {
        for (const auto &chunk : loadedByDistance(context)) {
            if (chunkInRadius(context, chunk.first, chunk.second)) {
                pending_.push_back({chunk, true});
            }
        }
        lastChunk_ = playerChunk(context);
    }

    void queueUnmaskAll() {
        for (const auto &chunk : masked_) {
            pending_.push_back({chunk, false});
        }
    }

    static ChunkKey playerChunk(ModuleContext &context) {
        const auto &position = context.world().player().position;
        return {static_cast<int>(std::floor(position.x)) >> 4, static_cast<int>(std::floor(position.z)) >> 4};
    }

    void followRadius(ModuleContext &context) {
        if (!active_ || radius() == 0) {
            return;
        }
        const auto current = playerChunk(context);
        if (lastChunk_ && *lastChunk_ == current) {
            return;
        }
        lastChunk_ = current;
        for (const auto &chunk : masked_) {
            if (!chunkInRadius(context, chunk.first, chunk.second)) {
                pending_.push_back({chunk, false});
            }
        }
        for (const auto &chunk : loadedByDistance(context)) {
            if (masked_.count(chunk) == 0 && chunkInRadius(context, chunk.first, chunk.second)) {
                pending_.push_back({chunk, true});
            }
        }
    }

    void reconfigure(ModuleContext &context) {
        refreshPalette(context);
        espColumns_.clear();
        pending_.clear();
        active_ = !classic() || sneaking_;
        if (!active_) {
            queueUnmaskAll();
            return;
        }
        lastChunk_.reset();
        for (const auto &chunk : masked_) {
            if (!chunkInRadius(context, chunk.first, chunk.second)) {
                pending_.push_back({chunk, false});
            }
        }
        queueRadius(context);
    }

    void forgetWorld() {
        active_ = false;
        warmUntil_ = std::chrono::steady_clock::now() + kWorldWarmUp;
        boxes_.clear();
        wanted_.clear();
        espTicks_ = kEspRefreshTicks;
        masked_.clear();
        pending_.clear();
        espColumns_.clear();
        mappings_.clear();
        lastChunk_.reset();
        paletteStale_ = true;
    }

    void refreshEsp(ModuleContext &context) {
        ensurePalette(context);
        const auto &blocks = context.blocks();
        std::map<ChunkKey, uint64_t> loaded;
        blocks.forEachColumn([&loaded](int chunkX, int chunkZ, uint64_t revision) {
            loaded.emplace(ChunkKey{chunkX, chunkZ}, revision);
        });
        for (auto column = espColumns_.begin(); column != espColumns_.end();) {
            const auto found = loaded.find(column->first);
            const bool keep = found != loaded.end() && chunkInRadius(context, column->first.first, column->first.second);
            column = keep ? std::next(column) : espColumns_.erase(column);
        }
        const auto &position = context.world().player().position;
        const int reach = static_cast<int>(kEspDistance) / 16 + 1;
        const int centerX = static_cast<int>(std::floor(position.x)) >> 4;
        const int centerZ = static_cast<int>(std::floor(position.z)) >> 4;
        for (const auto &[chunk, revision] : loaded) {
            if (std::abs(chunk.first - centerX) > reach || std::abs(chunk.second - centerZ) > reach ||
                !chunkInRadius(context, chunk.first, chunk.second)) {
                continue;
            }
            auto &column = espColumns_[chunk];
            if (column.revision == revision) {
                continue;
            }
            column.revision = revision;
            column.blocks.clear();
            const auto found = blocks.findInColumn(chunk.first, chunk.second, [this](const BlockState &state) {
                return configured(state.name);
            });
            for (const auto &block : found) {
                const auto lookup = blocks.blockAt(block.x, block.y, block.z);
                if (lookup.found()) {
                    column.blocks.push_back({block, lookup.state->name});
                }
            }
        }
    }

    ChoiceSetting &mode_;
    IntegerSetting &radius_;
    ToggleSetting &ores_;
    ToggleSetting &bases_;
    ToggleSetting &water_;
    ToggleSetting &lava_;
    ToggleSetting &esp_;
    TextSetting &custom_;
    TextSetting &excluded_;
    TextSetting &colors_;
    bool active_ = false;
    bool sneaking_ = false;
    bool paletteStale_ = false;
    std::string signature_;
    xray::Selection selection_;
    std::string colorsText_;
    uint32_t airId_ = 0;
    std::array<std::optional<uint32_t>, 9> masks_{};
    std::optional<uint32_t> barrierId_;
    std::unordered_map<uint32_t, std::pair<uint32_t, bool>> mappings_;
    std::set<ChunkKey> masked_;
    std::deque<std::pair<ChunkKey, bool>> pending_;
    std::optional<std::chrono::steady_clock::time_point> warmUntil_;
    std::optional<ChunkKey> lastChunk_;
    std::map<ChunkKey, EspColumn> espColumns_;
    std::map<BlockKey, EspBox> boxes_;
    std::map<BlockKey, uint32_t> wanted_;
    uint64_t espSerial_ = 0;
    int espTicks_ = kEspRefreshTicks;
};

SOLAR_MODULE(Xray);

}
}
