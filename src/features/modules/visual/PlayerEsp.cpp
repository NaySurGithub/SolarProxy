#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace solar {
namespace {

constexpr float kHorizontalDistance = 128.0f;
constexpr uint8_t kBoxAlpha = 190;
constexpr size_t kColorLength = 32;
constexpr double kAspectPrecision = 10000.0;
const std::string kHalf = "Half";
const std::string kFull = "Full";
const std::string kEspIdentifier = "solar:player_esp";
constexpr uint64_t kEspIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 45);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
const uint32_t kPlayerFallback = argb(255, 0, 0);
const uint32_t kFriendFallback = argb(20, 180, 20);

class PlayerEsp final : public Module {
public:
    PlayerEsp()
        : Module({"player_esp", "PlayerESP", ModuleCategory::Visual, "Draws boxes around players.", false, {"pesp"}}),
          mode_(choice("mode", "Mode", {kHalf, kFull}, kFull)),
          playerColor_(text("player_color", "Player Color (#RRGGBB)", "#FF0000", kColorLength)),
          friendColor_(text("friend_color", "Friend Color (#RRGGBB)", "#14B414", kColorLength)),
          throughWalls_(toggle("through_walls", "Through Walls", true)) {
        throughWalls_.setHint("Draws the boxes through blocks");
    }

    void onDisable(ModuleContext &context) override {
        for (const auto &[runtimeId, esp] : esp_) {
            remove(context, esp.id);
        }
        esp_.clear();
    }

    void onTick(ModuleContext &context) override {
        const auto &world = context.world();
        const auto &self = world.player();
        std::unordered_map<uint64_t, Esp> next;
        if (throughWalls_.value()) {
            for (const auto &[runtimeId, entity] : world.entities()) {
                if (runtimeId == self.runtimeId || isDead(entity) || isNonCombatant(entity.identifier) ||
                    !entity.isPlayer() || !inRange(self.position, entity.feetPosition())) {
                    continue;
                }
                const uint32_t rgb = color(context.friends().contains(entity), 255) & 0xFFFFFF;
                const bool half = mode_.value() == kHalf;
                auto esp = appearance(combatBox(context, entity), rgb, half);
                auto found = esp_.find(runtimeId);
                if (found != esp_.end()) {
                    esp.id = found->second.id;
                    if (esp.rgb != found->second.rgb || esp.scale != found->second.scale ||
                        esp.heightVariant != found->second.heightVariant ||
                        esp.depthVariant != found->second.depthVariant) {
                        update(context, esp);
                    }
                    esp_.erase(found);
                    move(context, esp.id, entity.feetPosition());
                } else {
                    esp.id = kEspIdBase | ++serial_;
                    spawn(context, esp, entity.feetPosition());
                }
                next[runtimeId] = esp;
            }
        }
        for (const auto &[runtimeId, esp] : esp_) {
            remove(context, esp.id);
        }
        esp_ = std::move(next);
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto &world = context.world();
        const auto &self = world.player();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == self.runtimeId || isDead(entity) || isNonCombatant(entity.identifier) ||
                !entity.isPlayer() || !inRange(self.position, entity.feetPosition())) {
                continue;
            }
            const bool isFriend = context.friends().contains(entity);
            if (!throughWalls_.value()) {
                box(context, canvas, entity, isFriend);
            }
        }
    }

private:
    static bool inRange(const Vector3f &origin, const Vector3f &target) {
        const float x = target.x - origin.x;
        const float z = target.z - origin.z;
        return x * x + z * z <= kHorizontalDistance * kHorizontalDistance;
    }

    uint32_t color(bool isFriend, uint8_t alpha) const {
        const uint32_t base = isFriend ? parseColor(friendColor_.value(), kFriendFallback)
                                       : parseColor(playerColor_.value(), kPlayerFallback);
        return withAlpha(base, alpha);
    }

    static Vector3f anchored(const Entity &entity, const Vector3f &offset, Shape &shape) {
        if (entity.uniqueId != 0) {
            shape.attachedTo = entity.uniqueId;
            return offset;
        }
        const auto feet = entity.feetPosition();
        return {feet.x + offset.x, feet.y + offset.y, feet.z + offset.z};
    }

    void box(ModuleContext &context, ShapeCanvas &canvas, const Entity &entity, bool isFriend) const {
        const auto size = combatBox(context, entity);
        const auto height = static_cast<float>(size.y);
        Vector3f offset{0.0f, height / 2.0f, 0.0f};
        Vector3f bounds{static_cast<float>(size.x), height, static_cast<float>(size.z)};
        if (mode_.value() == kHalf) {
            offset.y = height * 0.75f;
            bounds.y = height / 2.0f;
        }
        auto &shape = canvas.box("esp:" + std::to_string(entity.runtimeId), {}, bounds, color(isFriend, kBoxAlpha));
        shape.position = anchored(entity, offset, shape);
    }

    struct Esp {
        uint64_t id = 0;
        uint32_t rgb = 0;
        float scale = 1.0f;
        int32_t heightVariant = 0;
        int32_t depthVariant = 0;
    };

    static Esp appearance(const CombatVec &bounds, uint32_t rgb, bool half) {
        const auto dimension = [](double value, float fallback) {
            return std::isfinite(value) ? std::max(value, 0.001) : static_cast<double>(fallback);
        };
        const double width = dimension(bounds.x, kDefaultEntityWidth);
        const double height = dimension(bounds.y, kDefaultEntityHeight);
        const double depth = dimension(bounds.z, kDefaultEntityWidth);
        Esp esp;
        esp.rgb = rgb;
        esp.scale = static_cast<float>(width / kDefaultEntityWidth);
        esp.heightVariant =
            static_cast<int32_t>(std::lround(height / (kDefaultEntityHeight * esp.scale) * kAspectPrecision)) * 2 +
            (half ? 1 : 0);
        esp.depthVariant =
            static_cast<int32_t>(std::lround(depth / (kDefaultEntityWidth * esp.scale) * kAspectPrecision));
        return esp;
    }

    static EntityDataEntry entry(int32_t id, EntityDataFormat format) {
        EntityDataEntry data;
        data.mId = id;
        data.mFormat = format;
        return data;
    }

    static EntityDataMap appearanceMetadata(const Esp &esp) {
        auto variant = entry(kEntityVariantKey, EntityDataFormat::Int);
        variant.mIntValue = static_cast<int32_t>(esp.rgb);
        auto mark = entry(kEntityMarkVariantKey, EntityDataFormat::Int);
        mark.mIntValue = esp.heightVariant;
        auto depth = entry(kEntitySkinIdKey, EntityDataFormat::Int);
        depth.mIntValue = esp.depthVariant;
        auto scale = entry(kEntityScaleKey, EntityDataFormat::Float);
        scale.mFloatValue = esp.scale;
        EntityDataMap metadata;
        metadata.mEntries = {variant, mark, depth, scale};
        return metadata;
    }

    static void update(ModuleContext &context, const Esp &esp) {
        SetActorDataPacket packet;
        packet.mRuntimeActorId = static_cast<int64_t>(esp.id);
        packet.mMetadata = appearanceMetadata(esp);
        context.sendToPlayer(packet);
    }

    static void spawn(ModuleContext &context, const Esp &esp, const Vector3f &at) {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(esp.id);
        actor.mRuntimeActorId = static_cast<int64_t>(esp.id);
        actor.mIdentifier = kEspIdentifier;
        actor.mPosition = at;
        auto flags = entry(kEntityFlagsKey, EntityDataFormat::Long);
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        auto width = entry(kEntityWidthKey, EntityDataFormat::Float);
        width.mFloatValue = 0.0f;
        auto height = entry(kEntityHeightKey, EntityDataFormat::Float);
        height.mFloatValue = 0.0f;
        actor.mMetadata = appearanceMetadata(esp);
        actor.mMetadata.mEntries.insert(actor.mMetadata.mEntries.end(), {flags, width, height});
        context.sendToPlayer(actor);
    }

    static void move(ModuleContext &context, uint64_t id, const Vector3f &at) {
        MoveActorAbsolutePacket move;
        move.mRuntimeActorId = static_cast<int64_t>(id);
        move.mPosition = at;
        move.mTeleported = true;
        context.sendToPlayer(move);
    }

    static void remove(ModuleContext &context, uint64_t id) {
        RemoveActorPacket remove;
        remove.mUniqueActorId = static_cast<int64_t>(id);
        context.sendToPlayer(remove);
    }

    ChoiceSetting &mode_;
    TextSetting &playerColor_;
    TextSetting &friendColor_;
    ToggleSetting &throughWalls_;
    std::unordered_map<uint64_t, Esp> esp_;
    uint64_t serial_ = 0;
};

SOLAR_MODULE(PlayerEsp);

}
}
