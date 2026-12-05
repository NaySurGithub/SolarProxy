#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <chrono>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kSwingDebounce{75};
constexpr double kSurvivalReach = 3.5;
constexpr double kCreativeReach = 5.0;
const std::string kBlatant = "Blatant";
const std::string kCloset = "Closet";

EntityDataEntry floatEntry(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

void writeDimension(EntityDataMap &metadata, int32_t id, float value, bool append) {
    for (auto &entry : metadata.mEntries) {
        if (entry.mId == id) {
            entry.mFormat = EntityDataFormat::Float;
            entry.mFloatValue = value;
            return;
        }
    }
    if (append) {
        metadata.mEntries.push_back(floatEntry(id, value));
    }
}

class HitBox final : public Module {
public:
    HitBox()
        : Module({"hit_box", "HitBox", ModuleCategory::Combat, "Expands the hitboxes of other players."}),
          mode_(choice("mode", "Mode", {kBlatant, kCloset}, kBlatant)),
          forwardReach_(toggle("forward_reach", "Forward Reach " + chat::code('q') + "(Closet-only)", false)),
          ignoreFriends_(toggle("ignore_friends", "Ignore Friends", false)),
          x_(decimal("x", "X", 0.0, 0.0, 10.0, 0.05)),
          y_(decimal("y", "Y", 0.0, 0.0, 10.0, 0.05)),
          z_(decimal("z", "Z", 0.0, 0.0, 10.0, 0.05)) {
        setArrayInfo({"mode"});
        x_.setHint("Extra size along world X, split equally on both sides.");
        y_.setHint("Extra height above the player's feet.");
        z_.setHint("Extra size along world Z, split equally on both sides.");
        setForm(chat::code('q') + "Shortcuts: " + chat::code('p') + "/hitbox on, /hitbox off\n" + chat::gray() + "- " +
                    chat::code('6') + "Blatant" + chat::gray() +
                    ": Expands hitboxes visually and in reach, hits behind walls\n" + chat::gray() + "- " +
                    chat::code('6') + "Closet" + chat::gray() + ": No visual change, won't hit behind walls\n" +
                    chat::gray() + "- " + chat::code('6') + "Forward Reach" + chat::gray() +
                    ": Closet-only. Turn off to keep closet hitbox sideways-only\n" + chat::code('6') + "X/Y/Z" +
                    chat::gray() + ": Adds extra blocks along each world axis. Blatant visual width uses max(X, Z)",
                false);
        onServerPacket<AddActorPacket>([this](AddActorPacket &packet, PacketEvent &event) {
            spawnMetadata(event, static_cast<uint64_t>(packet.mRuntimeActorId), packet.mMetadata);
        });
        onServerPacket<AddPlayerPacket>([this](AddPlayerPacket &packet, PacketEvent &event) {
            spawnMetadata(event, static_cast<uint64_t>(packet.mRuntimeActorId), packet.mMetadata);
        });
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            const auto *entity = context.world().entity(static_cast<uint64_t>(packet.mRuntimeActorId));
            if (entity == nullptr || !blatant() || !hitBoxTargets(context, *entity)) {
                return;
            }
            const auto size = hitBoxSize(context, *entity);
            const auto width = static_cast<float>(std::max(size.x, size.z));
            const auto height = static_cast<float>(size.y);
            writeDimension(packet.mMetadata, kEntityWidthKey, width, false);
            writeDimension(packet.mMetadata, kEntityHeightKey, height, false);
            event.markModified();
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            const bool missed = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::MissedSwing));
            const bool startBreak =
                std::any_of(packet.mPlayerActions.begin(), packet.mPlayerActions.end(), [](const auto &action) {
                    return action.mAction == PlayerActionType::StartBreak;
                });
            if (missed || startBreak) {
                swing(event.context(), packet.mInteractRotationY, packet.mInteractRotationX);
            }
        });
        onClientPacket<PlayerActionPacket>([this](PlayerActionPacket &packet, PacketEvent &event) {
            if (packet.mAction == PlayerActionType::MissedSwing || packet.mAction == PlayerActionType::StartBreak) {
                const auto &player = event.context().world().player();
                swing(event.context(), player.yaw, player.pitch);
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        updateBoundingBoxes(context, blatant());
    }

    void onDisable(ModuleContext &context) override {
        updateBoundingBoxes(context, false);
    }

    void onSettingsChanged(ModuleContext &context) override {
        updateBoundingBoxes(context, blatant());
    }

private:
    bool blatant() const {
        return mode_.value() == kBlatant;
    }

    void spawnMetadata(PacketEvent &event, uint64_t runtimeId, EntityDataMap &metadata) {
        auto &context = event.context();
        const auto *entity = context.world().entity(runtimeId);
        if (entity == nullptr || !blatant() || !hitBoxTargets(context, *entity)) {
            return;
        }
        const auto size = hitBoxSize(context, *entity);
        const auto width = static_cast<float>(std::max(size.x, size.z));
        const auto height = static_cast<float>(size.y);
        writeDimension(metadata, kEntityWidthKey, width, true);
        writeDimension(metadata, kEntityHeightKey, height, true);
        event.markModified();
    }

    static void updateBoundingBoxes(ModuleContext &context, bool modified) {
        const auto &world = context.world();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (!entity.isPlayer() || runtimeId == world.player().runtimeId || isDead(entity)) {
                continue;
            }
            float width = entity.width;
            float height = entity.height;
            if (modified && hitBoxTargets(context, entity)) {
                const auto size = hitBoxSize(context, entity);
                width = static_cast<float>(std::max(size.x, size.z));
                height = static_cast<float>(size.y);
            }
            SetActorDataPacket packet;
            packet.mRuntimeActorId = static_cast<int64_t>(runtimeId);
            packet.mMetadata.mEntries.push_back(floatEntry(kEntityWidthKey, width));
            packet.mMetadata.mEntries.push_back(floatEntry(kEntityHeightKey, height));
            packet.mTick = world.player().tick;
            context.sendToPlayer(packet);
        }
    }

    void swing(ModuleContext &context, double yaw, double pitch) {
        if (!acceptSwing()) {
            return;
        }
        const bool isBlatant = blatant();
        if (!isBlatant && moduleEnabled(context, "reach")) {
            return;
        }
        const auto &player = context.world().player();
        const CombatVec origin = toCombatVec(player.position);
        const CombatVec direction = lookDirection(yaw, pitch);
        const double baseReach = player.gameMode == 1 ? kCreativeReach : kSurvivalReach;
        const bool forward = isBlatant || forwardReach_.value();
        const double limit = forward ? baseReach + hitBoxForwardGrowth(context, direction) : baseReach;
        const auto hit = rayEntity(
            context, origin, direction, limit,
            [&](const Entity &entity) -> std::optional<CombatVec> {
                if (!hitBoxTargets(context, entity)) {
                    return std::nullopt;
                }
                if (!forward) {
                    const CombatVec centre = toCombatVec(entity.feetPosition()) + CombatVec{0.0, entity.height / 2.0, 0.0};
                    if ((centre - origin).dot(direction) - entity.width / 2.0 > baseReach) {
                        return std::nullopt;
                    }
                }
                return hitBoxSize(context, entity);
            });
        if (!hit || (!isBlatant && reachPathBlocked(context, origin, direction, hit->distance))) {
            return;
        }
        attackEntity(context, *hit->entity, clickOffset(*hit));
    }

    bool acceptSwing() {
        const auto now = Clock::now();
        if (now - lastSwing_ < kSwingDebounce) {
            return false;
        }
        lastSwing_ = now;
        return true;
    }

    ChoiceSetting &mode_;
    ToggleSetting &forwardReach_;
    ToggleSetting &ignoreFriends_;
    DecimalSetting &x_;
    DecimalSetting &y_;
    DecimalSetting &z_;
    Clock::time_point lastSwing_{};
};

SOLAR_MODULE(HitBox);

}
}
