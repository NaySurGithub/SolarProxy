#include "solar/core/ChatStyle.h"
#include "solar/game/world/Ballistics.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kMaxTurn = 40.0;
constexpr double kTorsoRatio = 0.6;
constexpr double kMaxTargetSpeed = 0.5;
constexpr int kMaxLeadTicks = 20;
constexpr double kPi = 3.14159265358979323846;
constexpr std::chrono::milliseconds kTick{50};
constexpr std::chrono::milliseconds kMinimumSample{40};
constexpr std::array<double, 4> kLeadFractions = {1.0, 0.75, 0.5, 0.25};
constexpr int kFullTridentDraw = 10;

enum class Launch { Drawn, Instant };
enum class Family { Bows, Tridents, Throwables, Potions, Pearls };

struct ProjectileItem {
    const char *identifier;
    Launch launch;
    Family family;
    ProjectilePhysics physics;
};

constexpr double kArrowGravity = 0.05;
constexpr double kThrownGravity = 0.03;
constexpr double kDrag = 0.99;

const std::array<ProjectileItem, 10> kItems{{
    {"minecraft:bow", Launch::Drawn, Family::Bows, {0.0, kArrowGravity, kDrag}},
    {"minecraft:crossbow", Launch::Instant, Family::Bows, {3.15, kArrowGravity, kDrag}},
    {"minecraft:trident", Launch::Drawn, Family::Tridents, {2.5, kArrowGravity, kDrag}},
    {"minecraft:snowball", Launch::Instant, Family::Throwables, {1.5, kThrownGravity, kDrag}},
    {"minecraft:egg", Launch::Instant, Family::Throwables, {1.5, kThrownGravity, kDrag}},
    {"minecraft:wind_charge", Launch::Instant, Family::Throwables, {1.5, 0.0, 1.0}},
    {"minecraft:splash_potion", Launch::Instant, Family::Potions, {0.5, 0.05, kDrag}},
    {"minecraft:lingering_potion", Launch::Instant, Family::Potions, {0.5, 0.05, kDrag}},
    {"minecraft:experience_bottle", Launch::Instant, Family::Potions, {0.7, 0.07, kDrag}},
    {"minecraft:ender_pearl", Launch::Instant, Family::Pearls, {1.5, kThrownGravity, kDrag}},
}};

const ProjectileItem *projectileItem(const std::string &identifier) {
    for (const auto &item : kItems) {
        if (identifier == item.identifier) return &item;
    }
    return nullptr;
}

double wrapDegrees(double value) {
    while (value <= -180.0) {
        value += 360.0;
    }
    while (value > 180.0) {
        value -= 360.0;
    }
    return value;
}

double approach(double current, double target, double maxStep) {
    return current + std::clamp(wrapDegrees(target - current), -maxStep, maxStep);
}

double horizontalLength(const CombatVec &value) {
    return std::sqrt(value.x * value.x + value.z * value.z);
}

CombatVec aimPoint(const Entity &target) {
    const auto feet = toCombatVec(target.feetPosition());
    const double height = std::max(static_cast<double>(target.height), static_cast<double>(kDefaultEntityHeight));
    return {feet.x, feet.y + height * kTorsoRatio, feet.z};
}

class ProjectileAimbot final : public Module {
public:
    ProjectileAimbot()
        : Module({"projectile_aimbot", "ProjectileAimbot", ModuleCategory::Combat,
                  "Solves the arc of bows, crossbows, tridents and thrown items and aims them at the nearest target.",
                  false, {"projaim", "bowaim", "bowaimbot"}}),
          range_(decimal("range", "Range", 60.0, 5.0, 120.0, 1.0)),
          bows_(toggle("bows", "Bows & Crossbows", true)),
          tridents_(toggle("tridents", "Tridents", true)),
          throwables_(toggle("throwables", "Snowballs, Eggs & Wind Charges", true)),
          potions_(toggle("potions", "Splash Potions & Bottles", false)),
          pearls_(toggle("pearls", "Ender Pearls", false)),
          playersOnly_(toggle("players_only", "Players Only", true)),
          includeFriends_(toggle("include_friends", "Include Friends", false)),
          predict_(toggle("predict", "Predict Movement", true)),
          autoRelease_(toggle("auto_release", "Auto Release", false)) {
        pearls_.setHint("Off by default: a pearl aimed at a player lands you on them");
        potions_.setHint("Throws splash potions and bottles at the target");
        setForm(chat::gray() + "Solves the arc of bows, crossbows, tridents and thrown items and aims them at the nearest "
                               "target.\n" +
                    chat::gray() + "The correction is server-side only: your own view never moves.\n" + chat::gray() +
                    "- " + chat::code('6') + "Predict Movement" + chat::gray() +
                    ": lead a moving target by its own speed\n" + chat::gray() + "- " + chat::code('6') +
                    "Auto Release" + chat::gray() + ": let a bow or trident go at full draw, once the aim has settled",
                false);
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemRelease) {
                drawing_ = false;
                return;
            }
            const auto *item = held(event.context());
            if (packet.mTransactionType != InventoryTransactionType::ItemUse ||
                packet.mActionType != static_cast<int32_t>(BlockUseKind::ClickAir) || item == nullptr ||
                item->launch != Launch::Drawn) {
                return;
            }
            const auto &player = event.context().world().player();
            drawing_ = true;
            startedAt_ = Clock::now();
            yaw_ = player.yaw;
            pitch_ = player.pitch;
            hasSample_ = false;
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &) override {
        drawing_ = false;
        aiming_ = false;
    }

private:
    const ProjectileItem *held(ModuleContext &context) const {
        const auto *item = projectileItem(itemIdentifier(context.inventory().heldItem()));
        if (item == nullptr) return nullptr;
        switch (item->family) {
        case Family::Bows: return bows_.value() ? item : nullptr;
        case Family::Tridents: return tridents_.value() ? item : nullptr;
        case Family::Throwables: return throwables_.value() ? item : nullptr;
        case Family::Potions: return potions_.value() ? item : nullptr;
        case Family::Pearls: return pearls_.value() ? item : nullptr;
        }
        return nullptr;
    }

    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        const auto *item = held(context);
        if (item == nullptr) {
            drawing_ = false;
            aiming_ = false;
            return false;
        }
        ProjectilePhysics physics = item->physics;
        int drawTicks = 0;
        if (item->launch == Launch::Drawn) {
            if (!drawing_) {
                return false;
            }
            drawTicks = static_cast<int>((Clock::now() - startedAt_) / kTick);
            if (physics.speed <= 0.0) physics.speed = arrowSpeed(drawTicks);
            if (physics.speed <= 0.0) {
                return false;
            }
        } else if (!aiming_) {
            const auto &player = context.world().player();
            aiming_ = true;
            yaw_ = player.yaw;
            pitch_ = player.pitch;
            hasSample_ = false;
        }
        const CombatVec eye = toCombatVec(context.world().player().position);
        const auto *target = selectTarget(context, eye);
        if (target == nullptr) {
            return false;
        }
        const CombatVec velocity = sampleVelocity(*target);
        const auto solved = aimAt(context, eye, *target, velocity, physics);
        if (!solved) {
            return false;
        }
        const auto [solvedYaw, solvedPitch] = *solved;
        yaw_ = approach(yaw_, solvedYaw, kMaxTurn);
        pitch_ = approach(pitch_, solvedPitch, kMaxTurn);
        input.mRotation = {static_cast<float>(pitch_), static_cast<float>(yaw_), static_cast<float>(yaw_)};
        input.mInteractRotationX = static_cast<float>(pitch_);
        input.mInteractRotationY = static_cast<float>(yaw_);
        const int fullDraw = item->family == Family::Tridents ? kFullTridentDraw : kFullBowDraw;
        if (item->launch == Launch::Drawn && autoRelease_.value() && drawTicks >= fullDraw &&
            std::abs(wrapDegrees(solvedYaw - yaw_)) <= 1.0 &&
            std::abs(solvedPitch - pitch_) <= 1.0) {
            release(context);
        }
        return true;
    }

    void release(ModuleContext &context) {
        auto &inventory = context.inventory();
        context.sendToServer(releaseItemTransaction(inventory.selectedSlot(), inventory.heldItem(),
                                                    context.world().player().position));
        drawing_ = false;
    }

    bool validTarget(ModuleContext &context, const Entity &target, const CombatVec &eye) const {
        if (target.runtimeId == context.world().player().runtimeId || isDead(target) ||
            isNonCombatant(target.identifier) || isCombatBot(context, target)) {
            return false;
        }
        if (playersOnly_.value() && !target.isPlayer()) {
            return false;
        }
        if (target.isPlayer() && !includeFriends_.value() && context.friends().contains(target)) {
            return false;
        }
        const CombatVec delta = aimPoint(target) - eye;
        return delta.dot(delta) <= range_.value() * range_.value();
    }

    const Entity *selectTarget(ModuleContext &context, const CombatVec &eye) const {
        const Entity *best = nullptr;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (!validTarget(context, entity, eye)) {
                continue;
            }
            const CombatVec delta = aimPoint(entity) - eye;
            const double distance = delta.dot(delta);
            if (best == nullptr || distance < bestDistance) {
                best = &entity;
                bestDistance = distance;
            }
        }
        return best;
    }

    CombatVec sampleVelocity(const Entity &target) {
        const auto now = Clock::now();
        const CombatVec point = toCombatVec(target.feetPosition());
        if (!hasSample_ || trackedId_ != target.runtimeId) {
            trackedId_ = target.runtimeId;
            lastPoint_ = point;
            lastSampled_ = now;
            velocity_ = {};
            steadiness_ = 1.0;
            hasSample_ = true;
            return velocity_;
        }
        const auto elapsed = now - lastSampled_;
        if (elapsed < kMinimumSample) {
            return velocity_;
        }
        const double ticks = std::chrono::duration<double>(elapsed) / std::chrono::duration<double>(kTick);
        const CombatVec delta = point - lastPoint_;
        const CombatVec sample{delta.x / ticks, 0.0, delta.z / ticks};
        lastPoint_ = point;
        lastSampled_ = now;
        if (std::sqrt(sample.dot(sample)) > kMaxTargetSpeed) {
            return velocity_;
        }
        steadiness_ = steadiness(steadiness_, velocity_, sample);
        velocity_ = velocity_ * 0.6 + sample * 0.4;
        return velocity_;
    }

    static double steadiness(double current, const CombatVec &velocity, const CombatVec &sample) {
        const double velocityLength = std::sqrt(velocity.dot(velocity));
        const double sampleLength = std::sqrt(sample.dot(sample));
        if (velocityLength < 0.01 || sampleLength < 0.01) {
            return current;
        }
        const double agreement = std::max(0.0, velocity.dot(sample) / (velocityLength * sampleLength));
        return current * 0.7 + agreement * 0.3;
    }

    CombatVec leadPoint(ModuleContext &context, const CombatVec &base, const CombatVec &velocity, double ticks) const {
        const CombatVec lead = velocity * (ticks * std::clamp(steadiness_, 0.0, 1.0));
        for (const double fraction : kLeadFractions) {
            const CombatVec candidate = base + lead * fraction;
            if (!solidAt(context, candidate)) {
                return candidate;
            }
        }
        return base;
    }

    std::optional<std::pair<double, double>> aimAt(ModuleContext &context, const CombatVec &eye, const Entity &target,
                                                   const CombatVec &velocity, const ProjectilePhysics &physics) const {
        const CombatVec base = aimPoint(target);
        CombatVec point = base;
        const bool predict = predict_.value();
        const int iterations = predict ? 3 : 1;
        double angle = 0.0;
        for (int iteration = 0; iteration < iterations; ++iteration) {
            const CombatVec delta = point - eye;
            const double aimYaw = yawPitchTowards(delta).first;
            const auto solved = solveProjectile(context, eye, aimYaw, physics, horizontalLength(delta), delta.y);
            if (!solved) {
                return std::nullopt;
            }
            angle = solved->angle;
            if (!predict) {
                break;
            }
            point = leadPoint(context, base, velocity, std::min(solved->ticks, kMaxLeadTicks));
        }
        return std::make_pair(yawPitchTowards(point - eye).first, -angle * 180.0 / kPi);
    }

    DecimalSetting &range_;
    ToggleSetting &bows_;
    ToggleSetting &tridents_;
    ToggleSetting &throwables_;
    ToggleSetting &potions_;
    ToggleSetting &pearls_;
    ToggleSetting &playersOnly_;
    ToggleSetting &includeFriends_;
    ToggleSetting &predict_;
    ToggleSetting &autoRelease_;
    bool drawing_ = false;
    bool aiming_ = false;
    Clock::time_point startedAt_{};
    double yaw_ = 0.0;
    double pitch_ = 0.0;
    uint64_t trackedId_ = 0;
    CombatVec lastPoint_;
    Clock::time_point lastSampled_{};
    CombatVec velocity_;
    double steadiness_ = 1.0;
    bool hasSample_ = false;
};

SOLAR_MODULE(ProjectileAimbot);

}
}
