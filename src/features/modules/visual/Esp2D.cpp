#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace solar {
namespace {

const std::string kIdentifier = "solar:esp_2d";
constexpr uint64_t kIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 38);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
constexpr float kHorizontalDistance = 128.0f;
constexpr float kCenterHeight = 0.95f;
constexpr double kPi = 3.14159265358979;

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

int32_t healthPercent(const Entity &entity) {
    if (!entity.health || !entity.maxHealth || *entity.maxHealth <= 0.0f) return 100;
    return static_cast<int32_t>(std::clamp(std::lround(*entity.health / *entity.maxHealth * 100.0f), 0L, 100L));
}

EntityDataEntry floatEntry(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

class Esp2D final : public Module {
public:
    Esp2D()
        : Module({"esp_2d", "2DESP", ModuleCategory::Visual, "Draws a 2D outline and health bar on players.", false,
                  {"2desp"}}) {}

    void onDisable(ModuleContext &context) override {
        for (const auto &[runtimeId, box] : boxes_) remove(context, box.id);
        boxes_.clear();
    }

    void onTick(ModuleContext &context) override {
        const auto &world = context.world();
        const auto &self = world.player();
        const auto &eye = self.position;
        std::unordered_map<uint64_t, Box> next;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == self.runtimeId || isDead(entity) || !entity.isPlayer()) continue;
            const auto feet = entity.feetPosition();
            const float dx = eye.x - feet.x, dz = eye.z - feet.z;
            if (dx * dx + dz * dz > kHorizontalDistance * kHorizontalDistance) continue;
            const Vector3f at{feet.x, feet.y + kCenterHeight, feet.z};
            const auto yaw = static_cast<float>(std::atan2(-dx, dz) * 180.0 / kPi);
            auto found = boxes_.find(runtimeId);
            const int32_t health = healthPercent(entity);
            if (found == boxes_.end()) {
                Box box{kIdBase | ++serial_, at, yaw, health};
                spawn(context, box);
                next[runtimeId] = box;
                continue;
            }
            Box box = found->second;
            boxes_.erase(found);
            if (box.health != health) {
                box.health = health;
                SetActorDataPacket data;
                data.mRuntimeActorId = static_cast<int64_t>(box.id);
                data.mMetadata.mEntries = {intEntry(kEntityVariantKey, health)};
                context.sendToPlayer(data);
            }
            if (box.at.x != at.x || box.at.y != at.y || box.at.z != at.z || std::fabs(box.yaw - yaw) >= 0.5f) {
                box.at = at;
                box.yaw = yaw;
                MoveActorAbsolutePacket move;
                move.mRuntimeActorId = static_cast<int64_t>(box.id);
                move.mPosition = at;
                move.mRotation = {0.0f, yaw, yaw};
                move.mTeleported = true;
                context.sendToPlayer(move);
            }
            next[runtimeId] = box;
        }
        for (const auto &[runtimeId, box] : boxes_) remove(context, box.id);
        boxes_ = std::move(next);
    }

private:
    struct Box {
        uint64_t id = 0;
        Vector3f at;
        float yaw = 0.0f;
        int32_t health = 100;
    };

    void spawn(ModuleContext &context, const Box &box) const {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(box.id);
        actor.mRuntimeActorId = static_cast<int64_t>(box.id);
        actor.mIdentifier = kIdentifier;
        actor.mPosition = box.at;
        actor.mRotation = {0.0f, box.yaw};
        actor.mHeadRotation = box.yaw;
        actor.mBodyRotation = box.yaw;
        EntityDataEntry flags;
        flags.mId = kEntityFlagsKey;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        actor.mMetadata.mEntries = {flags, intEntry(kEntityVariantKey, box.health),
                                    floatEntry(kEntityWidthKey, 0.0f),
                                    floatEntry(kEntityHeightKey, 0.0f)};
        context.sendToPlayer(actor);
    }

    static void remove(ModuleContext &context, uint64_t id) {
        RemoveActorPacket packet;
        packet.mUniqueActorId = static_cast<int64_t>(id);
        context.sendToPlayer(packet);
    }

    std::unordered_map<uint64_t, Box> boxes_;
    uint64_t serial_ = 0;
};

SOLAR_MODULE(Esp2D);

}
}
