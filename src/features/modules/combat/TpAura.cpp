#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kOrbitRadius = 1.25;
constexpr double kOrbitStep = 0.28;
constexpr double kBaseOffset = -0.65;
constexpr double kHeightStep = 0.1;

class TpAura final : public Module {
public:
    TpAura()
        : Module({"tp_aura", "TPAura", ModuleCategory::Combat, "Orbits the nearest player and attacks them."}),
          distance_(decimal("distance", "Distance", 1.5, 1.0, 6.0, 0.1)), cps_(integer("cps", "CPS", 8, 1, 255)),
          height_(integer("height", "Height", 0, 0, 10)) {
        setArrayInfo({"distance"});
        setUsages({"reach <amount>"});
    }

    void onEnable(ModuleContext &context) override {
        reset();
        locked_ = moduleEnabled(context, "kill_aura") || moduleEnabled(context, "infinite_aura");
        if (locked_) {
            context.message(chat::red() +
                            tr(context, "You cannot use this while KillAura or InfiniteAura is enabled. Disable them first."));
        }
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

    void onClickTick(ModuleContext &context) override {
        if (locked_) {
            locked_ = false;
            if (auto *host = context.moduleHost()) {
                host->setEnabled(*this, false);
            }
            return;
        }
        const auto *target = lockedTarget(context);
        if (target == nullptr) {
            target = nearestPlayerTarget(context, distance_.value());
        }
        if (target == nullptr) {
            targetRuntimeId_ = 0;
            return;
        }
        const auto &player = context.world().player();
        const auto &origin = player.position;
        const auto &center = target->position;
        if (targetRuntimeId_ != target->runtimeId) {
            targetRuntimeId_ = target->runtimeId;
            orbitAngle_ = std::atan2(origin.z - center.z, origin.x - center.x);
        }
        orbitAngle_ += kOrbitStep;
        const auto now = Clock::now();
        const bool attackReady = !nextAttack_ || now >= *nextAttack_;
        const Position destination{center.x + std::cos(orbitAngle_) * kOrbitRadius,
                                   center.y + kBaseOffset + height_.value() * kHeightStep,
                                   center.z + std::sin(orbitAngle_) * kOrbitRadius};
        const double height = target->height > 0.0f ? target->height : kDefaultEntityHeight;
        const CombatVec look{center.x - destination.x, center.y + height * 0.5 - (destination.y + kPlayerEyeHeight),
                             center.z - destination.z};
        const auto [yaw, pitch] = yawPitchTowards(look);
        auto &teleporter = context.teleporter();
        teleporter.moveClient(destination, static_cast<float>(yaw), static_cast<float>(pitch),
                              static_cast<float>(yaw));
        context.sendToServer(*teleporter.syntheticInput(destination));
        if (!attackReady) {
            return;
        }
        attackEntity(context, *target);
        swingArm(context);
        nextAttack_ = now + std::chrono::duration_cast<Clock::duration>(
                                std::chrono::duration<double>(1.0 / fluctuatedCps(cps_.value())));
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.size() < 2 || arguments.front() != "reach") {
            return false;
        }
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, distance_, arguments[1]);
            context.message(chat::code('6') + trf(context, "{0} Reach has been set to {1}!", {"TPAura", chat::code('6') + distance_.valueText()}));
        }
        return true;
    }

private:
    const Entity *lockedTarget(ModuleContext &context) const {
        if (targetRuntimeId_ == 0) {
            return nullptr;
        }
        const auto *entity = context.world().entity(targetRuntimeId_);
        if (entity == nullptr || !entity->isPlayer() || isDead(*entity) || context.friends().contains(*entity)) {
            return nullptr;
        }
        return entity;
    }

    void reset() {
        nextAttack_.reset();
        orbitAngle_ = 0.0;
        targetRuntimeId_ = 0;
    }

    DecimalSetting &distance_;
    IntegerSetting &cps_;
    IntegerSetting &height_;
    bool locked_ = false;
    uint64_t targetRuntimeId_ = 0;
    double orbitAngle_ = 0.0;
    std::optional<Clock::time_point> nextAttack_;
};

SOLAR_MODULE(TpAura);

}
}
