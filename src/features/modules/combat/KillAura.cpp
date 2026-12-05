#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kTargetLockWindow{400};
constexpr double kPi = 3.14159265358979323846;
const std::string kSingle = "Single";

double angleDifference(double from, double to) {
    double difference = std::fmod(to - from + kPi, 2.0 * kPi);
    if (difference < 0.0) {
        difference += 2.0 * kPi;
    }
    return difference - kPi;
}

double distanceSquared(const Vector3f &left, const Vector3f &right) {
    const double x = left.x - right.x;
    const double y = left.y - right.y;
    const double z = left.z - right.z;
    return x * x + y * y + z * z;
}

class KillAura final : public Module {
public:
    KillAura()
        : Module({"kill_aura", "KillAura", ModuleCategory::Combat, "Attacks entities around you automatically."}),
          cps_(integer("cps", "CPS", 8, 1, 255)), distance_(decimal("distance", "Reach", 4.0, 1.0, 8.0, 0.5)),
          mode_(choice("mode", "Mode", {"Multi", kSingle}, kSingle)),
          playersOnly_(toggle("players", "Players Only", false)),
          weaponsOnly_(toggle("weapons_only", "Weapons Only", false)), fov_(toggle("fov", "FOV Check", false)),
          fovDegrees_(decimal("fov_angle", "FOV Angle", 90.0, 1.0, 360.0, 1.0)),
          damageIndicator_(toggle("damage_indicator", "Damage Indicator", false)),
          stopWhenEating_(toggle("stop_when_eating", "Stop When Eating", true)) {
        setArrayInfo({"mode"});
        setForm({}, false);
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &) {
            lastInput_ = std::make_unique<PlayerAuthInputPacket>(packet);
        });
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *entity = clientAttackTarget(event.context(), packet)) {
                markCombatTarget(event.context(), *entity);
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        context.automation().oomphTick = 0;
        lastHit_.reset();
        lockedTarget_ = 0;
        lockedSince_ = {};
    }

    void onClickTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (!player.initialized || player.health <= 0.0f) {
            return;
        }
        if (stopWhenEating_.value() && context.automation().eating) {
            return;
        }
        const auto now = Clock::now();
        if (lastHit_ && now - *lastHit_ < clickCooldown(context, cps_.value())) {
            return;
        }
        lastHit_ = now;
        if (mode_.value() == kSingle) {
            single(context, now);
            return;
        }
        lockedTarget_ = 0;
        lockedSince_ = {};
        const bool oomph = oomphActive(context);
        const double limit = distance_.value() * distance_.value();
        bool attacked = false;
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (distanceSquared(entity.position, player.position) > limit || !valid(context, entity, true)) {
                continue;
            }
            attackEntity(context, entity);
            attacked = true;
            if (oomph) {
                finish(context, entity);
            }
        }
        if (attacked) {
            if (!oomph) {
                swingArm(context);
            }
            context.flushServer();
        }
    }

private:
    void single(ModuleContext &context, Clock::time_point now) {
        if (const auto *target = combatTarget(context)) {
            if (valid(context, *target, true)) {
                attackEntity(context, *target);
                finish(context, *target);
                context.flushServer();
                return;
            }
            if (keepLock(now, target->runtimeId)) {
                return;
            }
            clearCombatTarget(context, target->runtimeId);
            lockedTarget_ = 0;
            lockedSince_ = {};
        }
        const auto &player = context.world().player();
        const double limit = distance_.value() * distance_.value();
        const Entity *best = nullptr;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            const double distance = distanceSquared(entity.position, player.position);
            if (distance > limit || !valid(context, entity, false)) {
                continue;
            }
            if (distance < bestDistance) {
                bestDistance = distance;
                best = &entity;
            }
        }
        if (best != nullptr) {
            attackEntity(context, *best);
            finish(context, *best);
            context.flushServer();
        }
    }

    bool keepLock(Clock::time_point now, uint64_t runtimeId) {
        if (runtimeId != lockedTarget_ || lockedSince_ == Clock::time_point{}) {
            lockedSince_ = now;
            lockedTarget_ = runtimeId;
        }
        return now - lockedSince_ < kTargetLockWindow;
    }

    bool valid(ModuleContext &context, const Entity &target, bool checkDistance) const {
        const auto &player = context.world().player();
        if (target.runtimeId == player.runtimeId || isDead(target) ||
            isNonCombatant(target.identifier)) {
            return false;
        }
        if (target.isPlayer() && context.friends().contains(target)) {
            return false;
        }
        if (playersOnly_.value() && !target.isPlayer()) {
            return false;
        }
        if (weaponsOnly_.value() && !isWeapon(itemIdentifier(context.inventory().heldItem()))) {
            return false;
        }
        if (fov_.value() && !withinView(player, target.position)) {
            return false;
        }
        return !checkDistance ||
               distanceSquared(target.position, player.position) <= distance_.value() * distance_.value();
    }

    bool withinView(const PlayerState &player, const Vector3f &target) const {
        const double halfFov = fovDegrees_.value() * kPi / 180.0 * 0.5;
        const double yaw = player.yaw * kPi / 180.0;
        const double bearing =
            std::atan2(target.z - player.position.z, target.x - player.position.x) - kPi / 2.0;
        return std::abs(angleDifference(yaw, bearing)) <= halfFov;
    }

    void finish(ModuleContext &context, const Entity &target) {
        swingArm(context);
        if (!oomphActive(context) || lastInput_ == nullptr) {
            return;
        }
        PlayerAuthInputPacket input = *lastInput_;
        removeInputFlag(input, PlayerAuthInputData::PerformItemInteraction);
        removeInputFlag(input, PlayerAuthInputData::PerformItemStackRequest);
        removeInputFlag(input, PlayerAuthInputData::PerformBlockActions);
        input.mHasItemUseTransaction = false;
        input.mHasItemStackRequest = false;
        input.mPlayerActions.clear();
        input.mTick = oomphTick(context, input.mTick);
        addInputFlag(input, PlayerAuthInputData::MissedSwing);
        const MotionVector eye{input.mPosition.x, input.mPosition.y, input.mPosition.z};
        faceTowards(input, eye, {target.position.x, target.position.y + target.height / 2.0f, target.position.z});
        context.sendToServer(input);
    }

    IntegerSetting &cps_;
    DecimalSetting &distance_;
    ChoiceSetting &mode_;
    ToggleSetting &playersOnly_;
    ToggleSetting &weaponsOnly_;
    ToggleSetting &fov_;
    DecimalSetting &fovDegrees_;
    ToggleSetting &damageIndicator_;
    ToggleSetting &stopWhenEating_;
    std::optional<Clock::time_point> lastHit_;
    uint64_t lockedTarget_ = 0;
    Clock::time_point lockedSince_{};
    std::unique_ptr<PlayerAuthInputPacket> lastInput_;
};

SOLAR_MODULE(KillAura);

}
}
