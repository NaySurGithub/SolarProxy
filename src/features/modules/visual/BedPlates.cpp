#include "solar/game/world/BlockPalette.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kRange = 100;
constexpr int kLayers = 3;
constexpr size_t kSlots = 6;
constexpr auto kScanInterval = std::chrono::seconds(2);
constexpr auto kCountInterval = std::chrono::milliseconds(500);
constexpr float kPlateHeight = 1.0f;
constexpr float kScalePerBlock = 0.12f;
constexpr float kMinimumScale = 0.3f;
constexpr int kMaximumShownDistance = 999;
const std::string kIdentifier = "solar:bed_plate";
constexpr uint64_t kIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 42);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;

const std::array<const char *, 63> kBlocks = {
    "minecraft:white_wool",
    "minecraft:orange_wool",
    "minecraft:magenta_wool",
    "minecraft:light_blue_wool",
    "minecraft:yellow_wool",
    "minecraft:lime_wool",
    "minecraft:pink_wool",
    "minecraft:gray_wool",
    "minecraft:light_gray_wool",
    "minecraft:cyan_wool",
    "minecraft:purple_wool",
    "minecraft:blue_wool",
    "minecraft:brown_wool",
    "minecraft:green_wool",
    "minecraft:red_wool",
    "minecraft:black_wool",
    "minecraft:white_terracotta",
    "minecraft:orange_terracotta",
    "minecraft:magenta_terracotta",
    "minecraft:light_blue_terracotta",
    "minecraft:yellow_terracotta",
    "minecraft:lime_terracotta",
    "minecraft:pink_terracotta",
    "minecraft:gray_terracotta",
    "minecraft:light_gray_terracotta",
    "minecraft:cyan_terracotta",
    "minecraft:purple_terracotta",
    "minecraft:blue_terracotta",
    "minecraft:brown_terracotta",
    "minecraft:green_terracotta",
    "minecraft:red_terracotta",
    "minecraft:black_terracotta",
    "minecraft:white_concrete",
    "minecraft:orange_concrete",
    "minecraft:magenta_concrete",
    "minecraft:light_blue_concrete",
    "minecraft:yellow_concrete",
    "minecraft:lime_concrete",
    "minecraft:pink_concrete",
    "minecraft:gray_concrete",
    "minecraft:light_gray_concrete",
    "minecraft:cyan_concrete",
    "minecraft:purple_concrete",
    "minecraft:blue_concrete",
    "minecraft:brown_concrete",
    "minecraft:green_concrete",
    "minecraft:red_concrete",
    "minecraft:black_concrete",
    "minecraft:glass",
    "minecraft:end_stone",
    "minecraft:obsidian",
    "minecraft:oak_planks",
    "minecraft:spruce_planks",
    "minecraft:ladder",
    "minecraft:sandstone",
    "minecraft:cobblestone",
    "minecraft:stone",
    "minecraft:bedrock",
    "minecraft:iron_block",
    "minecraft:gold_block",
    "minecraft:diamond_block",
    "minecraft:oak_log",
    "minecraft:hardened_clay"};

std::string blockName(const BlockState &state) {
    static const std::map<std::string, std::string> colored = {
        {"minecraft:wool", "_wool"}, {"minecraft:stained_hardened_clay", "_terracotta"}, {"minecraft:concrete", "_concrete"}};
    const auto found = colored.find(state.name);
    if (found == colored.end()) return state.name;
    const Tag *color = state.states.get("color");
    if (color == nullptr || color->getType() != Tag::Type::String) return state.name;
    auto value = color->asString();
    if (value == "silver") value = "light_gray";
    return "minecraft:" + value + found->second;
}

int blockIndex(const BlockState &state) {
    const auto name = blockName(state);
    for (size_t index = 0; index < kBlocks.size(); ++index) {
        if (name == kBlocks[index]) return static_cast<int>(index + 1);
    }
    return 0;
}

int stateNumber(const BlockState &state, const char *key) {
    const Tag *tag = state.states.get(key);
    if (tag == nullptr) return 0;
    switch (tag->getType()) {
    case Tag::Type::Byte: return tag->asByte();
    case Tag::Type::Short: return tag->asShort();
    case Tag::Type::Int: return tag->asInt();
    default: return 0;
    }
}

bool bedHead(const BlockState &state) {
    return state.name == "minecraft:bed" && stateNumber(state, "head_piece_bit") != 0;
}

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

class BedPlates final : public Module {
public:
    BedPlates()
        : Module({"bed_plates", "BedPlates", ModuleCategory::Visual, "Shows the blocks defending beds.", false,
                  {"bedplates"}}),
          showDistance_(toggle("show_distance", "Show Distance", true)) {}

    void onDisable(ModuleContext &context) override {
        for (const auto &[position, plate] : plates_) remove(context, plate.id);
        plates_.clear();
        lastScan_ = {};
        lastCount_ = {};
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (now - lastScan_ >= kScanInterval) {
            lastScan_ = now;
            scan(context);
        }
        if (now - lastCount_ >= kCountInterval) {
            lastCount_ = now;
            for (auto &[position, plate] : plates_) refresh(context, position, plate);
        }
        face(context);
    }

private:
    struct Plate {
        uint64_t id = 0;
        int direction = 0;
        int32_t variant = -1;
        int32_t markVariant = -1;
        float yaw = 0.0f;
        float pitch = 0.0f;
        float scale = 0.0f;
        int32_t shown = -1;
    };

    void scan(ModuleContext &context) {
        const auto &origin = context.world().player().position;
        std::map<BlockPos, int> beds;
        for (const auto &position : context.blocks().find(origin, kRange, bedHead)) {
            const auto lookup = context.blocks().blockAt(position.x, position.y, position.z);
            beds[position] = lookup.state ? stateNumber(*lookup.state, "direction") : 0;
        }
        for (auto it = plates_.begin(); it != plates_.end();) {
            if (beds.count(it->first) == 0) {
                remove(context, it->second.id);
                it = plates_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto &[position, direction] : beds) {
            if (plates_.count(position) != 0) continue;
            Plate plate;
            plate.id = kIdBase | ++serial_;
            plate.direction = direction;
            spawn(context, position, plate);
            refresh(context, position, plate);
            plates_[position] = plate;
        }
    }

    std::vector<int> defence(ModuleContext &context, const BlockPos &head, int direction) const {
        static const std::array<std::pair<int, int>, 4> kFoot = {{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
        const auto [footX, footZ] = kFoot[static_cast<size_t>(direction & 3)];
        std::array<std::map<int, int>, kLayers + 1> counts;
        for (int radius = 1; radius <= kLayers; ++radius) {
            const int minX = std::min(0, footX) - radius;
            const int maxX = std::max(0, footX) + radius;
            const int minZ = std::min(0, footZ) - radius;
            const int maxZ = std::max(0, footZ) + radius;
            for (int dy = 0; dy <= radius; ++dy) {
                for (int dx = minX; dx <= maxX; ++dx) {
                    for (int dz = minZ; dz <= maxZ; ++dz) {
                        const bool shell = dx == minX || dx == maxX || dz == minZ || dz == maxZ || dy == radius;
                        if (!shell) continue;
                        const double fromHead = std::hypot(dx, dz) + dy;
                        const double fromFoot = std::hypot(dx - footX, dz - footZ) + dy;
                        const int layer = fromHead > radius && fromFoot > radius ? radius + 1 : radius;
                        if (layer > kLayers) continue;
                        const auto lookup = context.blocks().blockAt(head.x + dx, head.y + dy, head.z + dz);
                        if (!lookup.state) continue;
                        const int index = blockIndex(*lookup.state);
                        if (index != 0) ++counts[static_cast<size_t>(layer)][index];
                    }
                }
            }
        }
        std::vector<int> shown;
        for (int layer = 1; layer <= kLayers; ++layer) {
            const auto &found = counts[static_cast<size_t>(layer)];
            if (found.empty()) break;
            std::vector<std::pair<int, int>> sorted(found.begin(), found.end());
            std::stable_sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
            for (const auto &[index, count] : sorted) {
                if (std::find(shown.begin(), shown.end(), index) == shown.end()) shown.push_back(index);
            }
        }
        if (shown.size() > kSlots) shown.resize(kSlots);
        return shown;
    }

    void refresh(ModuleContext &context, const BlockPos &head, Plate &plate) {
        const auto shown = defence(context, head, plate.direction);
        int32_t slots[kSlots] = {};
        for (size_t index = 0; index < shown.size(); ++index) slots[index] = shown[index];
        const int32_t variant = slots[0] + slots[1] * 64 + slots[2] * 4096 + slots[3] * 262144;
        const int32_t markVariant = slots[4] + slots[5] * 64 + static_cast<int32_t>(shown.size()) * 4096;
        if (variant == plate.variant && markVariant == plate.markVariant) return;
        plate.variant = variant;
        plate.markVariant = markVariant;
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(plate.id);
        data.mMetadata.mEntries = {intEntry(kEntityVariantKey, variant), intEntry(kEntityMarkVariantKey, markVariant)};
        context.sendToPlayer(data);
    }

    void spawn(ModuleContext &context, const BlockPos &head, Plate &plate) {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(plate.id);
        actor.mRuntimeActorId = static_cast<int64_t>(plate.id);
        actor.mIdentifier = kIdentifier;
        actor.mPosition = {head.x + 0.5f, head.y + kPlateHeight, head.z + 0.5f};
        EntityDataEntry flags;
        flags.mId = kEntityFlagsKey;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        EntityDataEntry size;
        size.mFormat = EntityDataFormat::Float;
        size.mFloatValue = 0.0f;
        EntityDataEntry width = size;
        width.mId = kEntityWidthKey;
        EntityDataEntry height = size;
        height.mId = kEntityHeightKey;
        actor.mMetadata.mEntries = {flags, width, height};
        context.sendToPlayer(actor);
    }

    void face(ModuleContext &context) {
        const auto &eye = context.world().player().position;
        for (auto &[head, plate] : plates_) {
            const float x = head.x + 0.5f;
            const float y = head.y + kPlateHeight;
            const float z = head.z + 0.5f;
            const double dx = eye.x - x;
            const double dy = eye.y - y;
            const double dz = eye.z - z;
            const auto yaw = static_cast<float>(std::atan2(-dx, dz) * 180.0 / 3.14159265358979);
            const auto pitch = static_cast<float>(-std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * 180.0 / 3.14159265358979);
            const auto distance = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
            const float scale = std::max(kMinimumScale, distance * kScalePerBlock);
            const int32_t shown =
                showDistance_.value() ? std::min(kMaximumShownDistance, static_cast<int>(std::sqrt(dx * dx + dz * dz))) + 1 : 0;
            if (shown != plate.shown) {
                plate.shown = shown;
                SetActorDataPacket data;
                data.mRuntimeActorId = static_cast<int64_t>(plate.id);
                data.mMetadata.mEntries = {intEntry(kEntitySkinIdKey, shown)};
                context.sendToPlayer(data);
            }
            if (std::fabs(scale - plate.scale) >= 0.05f) {
                plate.scale = scale;
                SetActorDataPacket data;
                data.mRuntimeActorId = static_cast<int64_t>(plate.id);
                EntityDataEntry entry;
                entry.mId = kEntityScaleKey;
                entry.mFormat = EntityDataFormat::Float;
                entry.mFloatValue = scale;
                data.mMetadata.mEntries = {entry};
                context.sendToPlayer(data);
            }
            if (std::fabs(yaw - plate.yaw) < 0.2f && std::fabs(pitch - plate.pitch) < 0.2f) continue;
            plate.yaw = yaw;
            plate.pitch = pitch;
            MoveActorAbsolutePacket move;
            move.mRuntimeActorId = static_cast<int64_t>(plate.id);
            move.mPosition = {x, y, z};
            move.mRotation = {pitch, yaw, yaw};
            context.sendToPlayer(move);
        }
    }

    static void remove(ModuleContext &context, uint64_t id) {
        RemoveActorPacket packet;
        packet.mUniqueActorId = static_cast<int64_t>(id);
        context.sendToPlayer(packet);
    }

    ToggleSetting &showDistance_;
    std::map<BlockPos, Plate> plates_;
    uint64_t serial_ = 0;
    Clock::time_point lastScan_{};
    Clock::time_point lastCount_{};
};

SOLAR_MODULE(BedPlates);

}
}
