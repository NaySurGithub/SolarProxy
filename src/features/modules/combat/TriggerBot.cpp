#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMinimumCps = 1;
constexpr int kMaximumCps = 255;

class TriggerBot final : public Module {
public:
    TriggerBot()
        : Module({"trigger_bot", "TriggerBot", ModuleCategory::Combat,
                  "Attacks the entity on your crosshair automatically.", false, {"tb"}}),
          cps_(integer("cps", "CPS (Hits Per Second)", 8, kMinimumCps, kMaximumCps)),
          weaponsOnly_(toggle("weapons_only", "Weapons Only", true)),
          playersOnly_(toggle("players_only", "Players Only", false)) {
        setArrayInfo({"cps"});
        setUsages({"<cps>"});
        setForm(chat::gray() + "Triggerbot will attack a player when you look at them.", true);
    }

    void onEnable(ModuleContext &) override {
        lastClick_.reset();
    }

    void onClickTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (!player.initialized || player.health <= 0.0f) {
            return;
        }
        auto &inventory = context.inventory();
        if (weaponsOnly_.value() && !isWeapon(itemIdentifier(inventory.heldItem()))) {
            return;
        }
        const auto now = Clock::now();
        if (lastClick_ && now - *lastClick_ < clickCooldown(context, cps_.value())) {
            return;
        }
        const CombatVec origin = toCombatVec(player.position);
        const CombatVec direction = lookDirection(player.yaw, player.pitch);
        double reach = reachDistance(context);
        if (moduleEnabled(context, "hit_box") && (moduleSetting(context, "hit_box", "mode") == std::string("Blatant") ||
                                                  moduleSetting(context, "hit_box", "forward_reach") == std::string("on"))) {
            reach += hitBoxForwardGrowth(context, direction);
        }
        const auto hit = rayEntity(context, origin, direction, reach,
                                   [&context](const Entity &entity) -> std::optional<CombatVec> {
                                       if (isNonCombatant(entity.identifier) || context.friends().contains(entity) ||
                                           isDead(entity) || isCombatBot(context, entity)) {
                                           return std::nullopt;
                                       }
                                       return combatBox(context, entity);
                                   });
        if (!hit || (playersOnly_.value() && !hit->entity->isPlayer()) ||
            meleePathBlocked(context, origin, direction, hit->distance)) {
            return;
        }
        attackEntity(context, *hit->entity, clickOffset(*hit));
        swingArm(context);
        lastClick_ = now;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.empty() || arguments.front().empty() ||
            !std::all_of(arguments.front().begin(), arguments.front().end(), [](unsigned char character) {
                return std::isdigit(character) != 0 || character == '-';
            })) {
            return false;
        }
        const int cps = std::clamp(std::atoi(arguments.front().c_str()), kMinimumCps, kMaximumCps);
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, cps_, std::to_string(cps));
        }
        context.message(chat::code('6') + trf(context, "{0} has been set to {1}!", {"TriggerBot", chat::code('6') + std::to_string(cps)}));
        return true;
    }

private:
    IntegerSetting &cps_;
    ToggleSetting &weaponsOnly_;
    ToggleSetting &playersOnly_;
    std::optional<Clock::time_point> lastClick_;
};

SOLAR_MODULE(TriggerBot);

}
}
