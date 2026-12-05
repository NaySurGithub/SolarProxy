#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/PlayerRotation.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace solar {
namespace {

constexpr double kFactorBase = 0.08;
constexpr double kFactorPerStrength = 0.09;
constexpr double kMaxStepPerStrength = 2.0;
constexpr int kReleaseTicks = 20;
constexpr double kSettledDegrees = 1.0;
constexpr double kMaxLeadSquared = 4.0;
constexpr int32_t kHandMarkVariant = 19528;

double wrapDegrees(double value) {
    value = std::fmod(value, 360.0);
    if (value <= -180.0) {
        value += 360.0;
    } else if (value > 180.0) {
        value -= 360.0;
    }
    return value;
}

CombatVec aimPoint(const Entity &target, const CombatVec &eye) {
    const auto feet = toCombatVec(target.feetPosition());
    const double halfWidth =
        std::max(static_cast<double>(target.width), static_cast<double>(kDefaultEntityWidth)) / 2.0;
    const double height = std::max(static_cast<double>(target.height), static_cast<double>(kDefaultEntityHeight));
    return {std::clamp(eye.x, feet.x - halfWidth, feet.x + halfWidth), std::clamp(eye.y, feet.y, feet.y + height),
            std::clamp(eye.z, feet.z - halfWidth, feet.z + halfWidth)};
}

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

Vector3f toVector(const CombatVec &value) {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
}

class AimAssist final : public Module {
public:
    AimAssist()
        : Module({"aim_assist",
                  "AimAssist",
                  ModuleCategory::Combat,
                  "Pulls your view towards the nearest target in front of you",
                  false,
                  {"aim"}}),
          range_(decimal("range", "Range", 6.0, 1.0, 16.0, 0.5)),
          angle_(decimal("angle", "FOV Angle", 90.0, 10.0, 360.0, 1.0)),
          strength_(integer("strength", "Strength", 5, 1, 10)), hitAssist_(toggle("hit_assist", "Hit Assist", true)),
          weaponsOnly_(toggle("weapons_only", "Weapons Only", false)),
          playersOnly_(toggle("players_only", "Players Only", true)),
          includeFriends_(toggle("include_friends", "Include Friends", false)) {
        setArrayInfo({"strength"});
        setForm(chat::gray() + "Pulls your view towards the nearest target in front of you.\n" + chat::gray() + "- " +
                    chat::code('6') + "Strength" + chat::gray() + ": how much of the gap is closed every tick\n" +
                    chat::gray() + "- " + chat::code('6') + "Hit Assist" + chat::gray() +
                    ": a swing that misses hits the target when it is in reach\n" + chat::gray() +
                    "Needs the Solar Visuals pack for the first-person hand.",
                false);
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (active_ && event.context().automation().camera.ownedBy(CameraOwner::AimAssist) &&
                clientAttackTarget(event.context(), packet) != nullptr) {
                swingHand(event.context());
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        release(context);
        target_ = 0;
    }

private:
    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        auto &camera = context.automation().camera;
        if (active_ && !camera.ownedBy(CameraOwner::AimAssist)) {
            release(context);
        }
        const bool blocked = !camera.availableTo(CameraOwner::AimAssist) || moduleEnabled(context, "kill_aura") ||
                             (weaponsOnly_.value() && !isWeapon(itemIdentifier(context.inventory().heldItem())));
        const CombatVec eye = toCombatVec(input.mPosition);
        const double clientYaw = input.mRotation.y;
        const double clientPitch = input.mRotation.x;
        if (active_) {
            aimYaw_ = wrapDegrees(aimYaw_ + wrapDegrees(clientYaw - lastClientYaw_));
            aimPitch_ = std::clamp(aimPitch_ + (clientPitch - lastClientPitch_), -90.0, 90.0);
        } else {
            aimYaw_ = clientYaw;
            aimPitch_ = clientPitch;
        }
        lastClientYaw_ = clientYaw;
        lastClientPitch_ = clientPitch;

        const auto *target = blocked ? nullptr : selectTarget(context, eye, aimYaw_);
        const double strength = strength_.value();
        const double factor = std::min(1.0, kFactorBase + kFactorPerStrength * strength);
        const double maxStep = kMaxStepPerStrength * strength;
        if (target == nullptr) {
            if (!active_) {
                return false;
            }
            aimYaw_ = wrapDegrees(aimYaw_ + std::clamp(wrapDegrees(clientYaw - aimYaw_) * factor, -maxStep, maxStep));
            aimPitch_ += std::clamp((clientPitch - aimPitch_) * factor, -maxStep, maxStep);
            const bool settled = std::abs(wrapDegrees(clientYaw - aimYaw_)) < kSettledDegrees &&
                                 std::abs(clientPitch - aimPitch_) < kSettledDegrees;
            if (settled || ++lostTicks_ > kReleaseTicks) {
                release(context);
                return false;
            }
            aimCamera(context, eye, aimYaw_, aimPitch_);
            applyPlayerRotation(input, aimYaw_, aimPitch_);
            return true;
        }
        lostTicks_ = 0;

        const CombatVec point = predictedPoint(*target, eye);
        const CombatVec delta = point - eye;
        const auto [targetYaw, targetPitch] = yawPitchTowards(delta);
        aimYaw_ = wrapDegrees(aimYaw_ + std::clamp(wrapDegrees(targetYaw - aimYaw_) * factor, -maxStep, maxStep));
        aimPitch_ =
            std::clamp(aimPitch_ + std::clamp((targetPitch - aimPitch_) * factor, -maxStep, maxStep), -90.0, 90.0);

        if (!active_ && !engage(context)) {
            return false;
        }
        aimCamera(context, eye, aimYaw_, aimPitch_);
        applyPlayerRotation(input, aimYaw_, aimPitch_);

        const double reach = reachDistance(context);
        if (hitAssist_.value() && input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::MissedSwing)) &&
            delta.dot(delta) <= reach * reach && hasUnobstructedPath(context, *target)) {
            removeInputFlag(input, PlayerAuthInputData::MissedSwing);
            attackEntity(context, *target);
            swingHand(context);
        }
        return true;
    }

    CombatVec predictedPoint(const Entity &target, const CombatVec &eye) {
        const CombatVec feet = toCombatVec(target.feetPosition());
        CombatVec lead{};
        if (target.runtimeId == trackedId_) {
            lead = feet - trackedFeet_;
            if (lead.dot(lead) > kMaxLeadSquared) {
                lead = {};
            }
        }
        trackedId_ = target.runtimeId;
        trackedFeet_ = feet;
        return aimPoint(target, eye) + lead;
    }

    bool engage(ModuleContext &context) {
        if (!context.automation().camera.acquire(context, CameraOwner::AimAssist)) {
            return false;
        }
        active_ = true;
        lostTicks_ = 0;
        setHand(context, kHandMarkVariant);
        context.automation().hud.set(HudSection::Overlay, "@ohc");
        return true;
    }

    void release(ModuleContext &context) {
        if (!active_) {
            return;
        }
        active_ = false;
        lostTicks_ = 0;
        context.automation().camera.release(context, CameraOwner::AimAssist);
        setHand(context, 0);
        context.automation().hud.hide(HudSection::Overlay);
    }

    void aimCamera(ModuleContext &context, const CombatVec &eye, double yaw, double pitch) const {
        context.automation().camera.lookAt(context, CameraOwner::AimAssist, toVector(eye),
                                           toVector(eye + lookDirection(yaw, pitch)));
    }

    void setHand(ModuleContext &context, int32_t mark) {
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(context.world().player().runtimeId);
        data.mMetadata.mEntries = {intEntry(kEntityMarkVariantKey, mark), intEntry(kEntityVariantKey, swing_)};
        context.sendToPlayer(data);
    }

    void swingHand(ModuleContext &context) {
        ++swing_;
        setHand(context, kHandMarkVariant);
    }

    bool eligible(ModuleContext &context, const Entity &entity) const {
        if (entity.runtimeId == context.world().player().runtimeId || isDead(entity) ||
            isNonCombatant(entity.identifier) || isCombatBot(context, entity)) {
            return false;
        }
        if (playersOnly_.value() && !entity.isPlayer()) {
            return false;
        }
        return includeFriends_.value() || !context.friends().contains(entity);
    }

    bool inRange(const Entity &entity, const CombatVec &eye, double viewYaw, double &distanceSquared) const {
        const CombatVec delta = aimPoint(entity, eye) - eye;
        distanceSquared = delta.dot(delta);
        const double range = range_.value();
        if (distanceSquared > range * range || distanceSquared <= 1e-6) {
            return false;
        }
        const double yaw = yawPitchTowards(delta).first;
        return std::abs(wrapDegrees(yaw - viewYaw)) <= angle_.value() / 2.0;
    }

    const Entity *selectTarget(ModuleContext &context, const CombatVec &eye, double viewYaw) {
        double distanceSquared = 0.0;
        if (const auto *current = context.world().entity(target_);
            current != nullptr && eligible(context, *current) && inRange(*current, eye, viewYaw, distanceSquared)) {
            return current;
        }
        const Entity *best = nullptr;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (eligible(context, entity) && inRange(entity, eye, viewYaw, distanceSquared) &&
                distanceSquared < bestDistance) {
                best = &entity;
                bestDistance = distanceSquared;
            }
        }
        target_ = best != nullptr ? best->runtimeId : 0;
        return best;
    }

    DecimalSetting &range_;
    DecimalSetting &angle_;
    IntegerSetting &strength_;
    ToggleSetting &hitAssist_;
    ToggleSetting &weaponsOnly_;
    ToggleSetting &playersOnly_;
    ToggleSetting &includeFriends_;
    uint64_t target_ = 0;
    bool active_ = false;
    int lostTicks_ = 0;
    int32_t swing_ = 0;
    double aimYaw_ = 0.0;
    double aimPitch_ = 0.0;
    double lastClientYaw_ = 0.0;
    double lastClientPitch_ = 0.0;
    uint64_t trackedId_ = 0;
    CombatVec trackedFeet_{};
};

SOLAR_MODULE(AimAssist);

}
}
