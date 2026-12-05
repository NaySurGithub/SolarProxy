#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Notifications.h"
#include "solar/interface/module/Translate.h"

#include <chrono>
#include <map>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

std::string field(char color, const std::string &value, size_t width) {
    const auto code = chat::code(color);
    return code + HudChannel::text(value, width - code.size());
}

class Notifications final : public Module {
public:
    Notifications()
        : Module({"notifications", "Notifications", ModuleCategory::Visual,
                  "Shows Solar's notifications as cards on the HUD instead of the game's toasts", true,
                  {"notifs"}}),
          positionX_(integer("pos_x", "Position X", HudChannel::kGridColumns - 1, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", HudChannel::kGridRows - 2, 0, HudChannel::kGridRows - 1)),
          duration_(decimal("duration", "Duration (s)", 4.0, 1.0, 15.0, 0.5)),
          moduleToggles_(toggle("module_toggles", "Module Toggles", true)) {
        moduleToggles_.setHint("A card when a module is switched on or off");
    }

    void onEnable(ModuleContext &context) override {
        states_.clear();
        snapshot(context, false);
    }

    void onDisable(ModuleContext &context) override {
        context.automation().notifications.clear();
        context.automation().hud.hide(HudSection::Notifications);
    }

    void onTick(ModuleContext &context) override {
        if (moduleToggles_.value()) {
            snapshot(context, true);
        }
        auto &queue = context.automation().notifications;
        const auto now = Clock::now();
        const auto duration = std::chrono::duration<double>(duration_.value());
        while (!queue.empty() && queue.front().shownAt != Clock::time_point{} &&
               now - queue.front().shownAt >= duration) {
            queue.pop_front();
        }
        if (queue.empty()) {
            context.automation().hud.hide(HudSection::Notifications);
            return;
        }
        std::string section = "@x" + HudChannel::cell(positionX_.value(), positionY_.value());
        for (size_t slot = 0; slot < HudChannel::kNotificationSlots; ++slot) {
            if (slot >= queue.size()) {
                section += std::string(HudChannel::kNotificationTitle + HudChannel::kNotificationText, '~');
                section += std::string(HudChannel::kNotificationBar, HudChannel::kHidden);
                continue;
            }
            auto &card = queue[slot];
            if (card.shownAt == Clock::time_point{}) {
                card.shownAt = now;
            }
            section += field('6', card.title, HudChannel::kNotificationTitle);
            section += field('f', card.text, HudChannel::kNotificationText);
            const double left = 1.0 - std::chrono::duration<double>(now - card.shownAt) / duration;
            const auto filled = static_cast<size_t>(std::max(0.0, left) * HudChannel::kNotificationBar + 0.999);
            for (size_t segment = 0; segment < HudChannel::kNotificationBar; ++segment) {
                section += segment < filled ? static_cast<char>('A' + segment) : HudChannel::kHidden;
            }
        }
        context.automation().hud.set(HudSection::Notifications, section);
    }

private:
    void snapshot(ModuleContext &context, bool announce) {
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return;
        }
        for (auto *module : host->modules()) {
            const auto &info = module->info();
            if (info.id == "notifications") {
                continue;
            }
            const bool enabled = host->isEnabled(*module);
            const auto known = states_.find(info.id);
            if (announce && known != states_.end() && known->second != enabled) {
                notify(context, info.name, tr(context, enabled ? "Enabled" : "Disabled"));
            }
            states_[info.id] = enabled;
        }
    }

    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    DecimalSetting &duration_;
    ToggleSetting &moduleToggles_;
    std::map<std::string, bool> states_;
};

SOLAR_MODULE(Notifications);

}
}
