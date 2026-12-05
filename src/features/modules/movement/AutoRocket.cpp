#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

const std::string kFireworkRocket = "minecraft:firework_rocket";
constexpr double kMinimumInterval = 0.5;
constexpr double kMaximumInterval = 10.0;

class AutoRocket final : public Module {
public:
    AutoRocket()
        : Module({"auto_rocket", "AutoRocket", ModuleCategory::Movement, "toggle auto rocket"}),
          interval_(decimal("interval_seconds", "Interval (seconds)", 1.5, kMinimumInterval, kMaximumInterval, 0.1)) {
        setUsages({"interval <seconds>"});
    }

    void onEnable(ModuleContext &) override {
        reset();
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

    void onTick(ModuleContext &context) override {
        const auto &inventory = context.inventory();
        const auto &held = inventory.heldItem();
        if (!context.world().player().gliding || held.isAir() || held.mCount <= 0 ||
            itemIdentifier(held) != kFireworkRocket) {
            return;
        }
        const double ticks =
            std::ceil(std::min(std::max(interval_.value(), kMinimumInterval), kMaximumInterval) * 20.0);
        const auto interval = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(ticks / 20.0));
        const auto now = Clock::now();
        if (launching_ && now - lastLaunch_ < interval) {
            return;
        }
        auto use = clickAirTransaction(inventory.selectedSlot(), held, context.world().player().position);
        use.mTriggerType = ItemUseTriggerType::PlayerInput;
        context.sendToServer(use);
        context.flushServer();
        lastLaunch_ = now;
        launching_ = true;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.size() < 2 || arguments.front() != "interval") {
            return false;
        }
        double seconds = 0.0;
        try {
            seconds = std::stod(arguments[1]);
        } catch (const std::exception &) {
            return false;
        }
        seconds = std::min(std::max(seconds, kMinimumInterval), kMaximumInterval);
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, interval_, std::to_string(seconds));
        }
        context.message(chat::code('6') + trf(context, "{0} Interval has been set to {1}!", {"AutoRocket", chat::code('6') + interval_.valueText()}));
        return true;
    }

private:
    void reset() {
        launching_ = false;
        lastLaunch_ = {};
    }

    DecimalSetting &interval_;
    bool launching_ = false;
    Clock::time_point lastLaunch_{};
};

SOLAR_MODULE(AutoRocket);

}
}
