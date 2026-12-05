#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <deque>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMinimumCps = 1;
constexpr int kMaximumCps = 255;
constexpr std::chrono::milliseconds kToggleDebounce{75};
constexpr std::chrono::milliseconds kDeficitFallback{25};
constexpr std::chrono::seconds kManualWindow{1};

class AutoClicker final : public Module {
public:
    AutoClicker()
        : Module({"auto_clicker", "AutoClicker", ModuleCategory::Combat, "Clicks for you while you are fighting.", false,
                  {"ac"}}),
          cps_(integer("cps", "CPS", 8, kMinimumCps, kMaximumCps)) {
        setArrayInfo({"cps"});
        setUsages({"<cps>"});
        onClientPacket<PlayerActionPacket>([this](PlayerActionPacket &packet, PacketEvent &event) {
            if (packet.mAction == PlayerActionType::MissedSwing || packet.mAction == PlayerActionType::StartBreak) {
                toggleActive(event.context());
            }
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            const bool missed = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::MissedSwing));
            const bool startBreak =
                std::any_of(packet.mPlayerActions.begin(), packet.mPlayerActions.end(), [](const auto &action) {
                    return action.mAction == PlayerActionType::StartBreak;
                });
            if (missed || startBreak) {
                toggleActive(event.context());
            }
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (clientAttackTarget(event.context(), packet) == nullptr) {
                return;
            }
            manualAttacks_.push_back(Clock::now());
            toggleActive(event.context());
        });
    }

    void onDisable(ModuleContext &) override {
        active_ = false;
        next_ = {};
    }

    void onClickTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (!active_ || (next_ != Clock::time_point{} && now < next_)) {
            return;
        }
        const auto &player = context.world().player();
        const CombatVec origin = toCombatVec(player.position);
        const CombatVec direction = lookDirection(player.yaw, player.pitch);
        const auto hit = rayEntity(context, origin, direction, reachDistance(context),
                                   [&context](const Entity &entity) -> std::optional<CombatVec> {
                                       if (isNonCombatant(entity.identifier) || context.friends().contains(entity)) {
                                           return std::nullopt;
                                       }
                                       return combatBox(context, entity);
                                   });
        if (hit && !reachPathBlocked(context, origin, direction, hit->distance)) {
            attackEntity(context, *hit->entity, clickOffset(*hit));
        } else {
            registerClick(context, false);
        }
        swingArm(context);
        next_ = now + delay(context);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        const auto &text = arguments.front();
        if (text.empty() || !std::all_of(text.begin(), text.end(), [](unsigned char character) {
                return std::isdigit(character) != 0 || character == '-';
            })) {
            return false;
        }
        const int cps = std::clamp(std::atoi(text.c_str()), kMinimumCps, kMaximumCps);
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, cps_, std::to_string(cps));
        }
        context.message(chat::code('6') + trf(context, "{0} has been set to {1}!", {"CPS", chat::code('6') + std::to_string(cps)}));
        return true;
    }

private:
    void toggleActive(ModuleContext &context) {
        const auto now = Clock::now();
        if (now - lastToggle_ < kToggleDebounce) {
            return;
        }
        lastToggle_ = now;
        active_ = !active_;
        next_ = active_ ? now + delay(context) : Clock::time_point{};
    }

    Clock::duration delay(ModuleContext &context) {
        if (moduleEnabled(context, "java_mode")) {
            return javaAttackCooldown(context);
        }
        const auto now = Clock::now();
        while (!manualAttacks_.empty() && now - manualAttacks_.front() > kManualWindow) {
            manualAttacks_.pop_front();
        }
        const double deficit = fluctuatedCps(cps_.value()) - static_cast<double>(manualAttacks_.size());
        if (deficit > 0.0) {
            return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / deficit));
        }
        return kDeficitFallback;
    }

    IntegerSetting &cps_;
    bool active_ = false;
    Clock::time_point next_{};
    Clock::time_point lastToggle_{};
    std::deque<Clock::time_point> manualAttacks_;
};

SOLAR_MODULE(AutoClicker);

}
}
