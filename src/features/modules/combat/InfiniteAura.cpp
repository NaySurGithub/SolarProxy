#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <chrono>
#include <optional>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kMinimumReach = 20.0;
constexpr double kMaximumReach = 10000.0;
constexpr double kVerticalOffset = -0.65;
constexpr double kForwardOffset = 1.5;

class InfiniteAura final : public Module {
public:
    InfiniteAura()
        : Module({"infinite_aura", "InfiniteAura", ModuleCategory::Combat,
                  "Teleports to distant players, attacks, then returns.", false, {"ia"}}),
          cps_(integer("cps", "CPS", 8, 1, 255)),
          reach_(decimal("reach", "Reach (minimum 20)", kMinimumReach, kMinimumReach, kMaximumReach, 1.0)),
          mode_(choice("mode", "Teleport Mode", teleportModeNames(), teleportModeNames().front())) {
        setArrayInfo({"mode"});
    }

    void onEnable(ModuleContext &context) override {
        nextAttack_.reset();
        locked_ = moduleEnabled(context, "kill_aura") || moduleEnabled(context, "tp_aura");
        if (locked_) {
            context.message(chat::red() + trf(context, "Disable {0} and {1} first.", {"KillAura", "TPAura"}));
        }
    }

    void onDisable(ModuleContext &) override {
        nextAttack_.reset();
    }

    void onClickTick(ModuleContext &context) override {
        if (locked_) {
            locked_ = false;
            if (auto *host = context.moduleHost()) {
                host->setEnabled(*this, false);
            }
            return;
        }
        const auto now = Clock::now();
        if (nextAttack_ && now < *nextAttack_) {
            return;
        }
        const auto *target = nearestPlayerTarget(context, std::max(reach_.value(), kMinimumReach));
        if (target == nullptr) {
            return;
        }
        const uint64_t runtimeId = target->runtimeId;
        const auto &origin = context.world().player().position;
        const Position home{origin.x, origin.y, origin.z};
        const Position destination{target->position.x, target->position.y + kVerticalOffset,
                                   target->position.z + kForwardOffset};
        if (travel(context, destination)) {
            const auto *current = context.world().entity(runtimeId);
            if (current != nullptr && !isDead(*current) && !context.friends().contains(*current)) {
                attackEntity(context, *current);
                swingArm(context);
            }
            travel(context, home);
        }
        nextAttack_ = Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                         std::chrono::duration<double>(1.0 / fluctuatedCps(cps_.value())));
    }

private:
    bool travel(ModuleContext &context, const Position &destination) {
        auto &teleporter = context.teleporter();
        if (parseTeleportMode(mode_.value()) == TeleportMode::SafeTween && !teleporter.reachable(destination)) {
            return false;
        }
        return teleporter.teleport(destination);
    }

    IntegerSetting &cps_;
    DecimalSetting &reach_;
    ChoiceSetting &mode_;
    bool locked_ = false;
    std::optional<Clock::time_point> nextAttack_;
};

SOLAR_MODULE(InfiniteAura);

}
}
