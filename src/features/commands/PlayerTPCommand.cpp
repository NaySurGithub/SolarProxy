#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Teleporter.h"
#include "solar/interface/module/Translate.h"

#include <vector>

namespace solar {
namespace {

const std::vector<std::string> kModeLabels = {SOLAR_TEXT("Normal"), SOLAR_TEXT("Tween"), SOLAR_TEXT("Safe Tween")};

void teleportToPlayer(ModuleContext &session, const std::string &target, TeleportMode mode) {
    const auto result = session.teleporter().teleportToPlayer(target, mode);
    if (!result) {
        if (!session.teleporter().lastTargetUnreachable()) {
            session.message(chat::failure(tr(session, "No matching tracked player was found.")));
        }
        return;
    }
    const auto green = chat::green();
    const auto &[name, position] = *result;
    if (isTweenMode(mode)) {
        session.message(green + trf(session, "Tweening to {0} at {1}.",
                                    {chat::highlight(name) + green,
                                     chat::highlight(chat::decimal(position.x) + ", " + chat::decimal(position.y) +
                                                     ", " + chat::decimal(position.z)) +
                                         green}));
        return;
    }
    session.message(green + trf(session, "Teleported to {0}.", {chat::highlight(name) + green}));
}

class PlayerTPCommand final : public Command {
public:
    PlayerTPCommand()
        : Command({"playertp", {}, "Teleports you to a tracked player", "[nearest|player] [normal|tween|safe_tween]"}) {
    }

    void execute(CommandContext &context) override {
        auto &session = context.session();
        if (context.count() == 0) {
            showForm(session);
            return;
        }
        TeleportMode mode = TeleportMode::Normal;
        if (context.count() > 1) {
            const auto parsed = parseTeleportMode(context.argument(1));
            if (!parsed) {
                throw CommandUsageError("unknown teleport mode");
            }
            mode = *parsed;
        }
        teleportToPlayer(session, context.argument(0), mode);
    }

private:
    static void showForm(ModuleContext &session) {
        std::vector<std::string> targets = {"Nearest"};
        std::vector<std::string> modeLabels;
        for (const auto &label : kModeLabels) {
            modeLabels.push_back(tr(session, label));
        }
        const auto names = session.teleporter().trackedPlayerNames();
        targets.insert(targets.end(), names.begin(), names.end());
        CustomForm form("PlayerTP");
        auto shownTargets = targets;
        shownTargets.front() = tr(session, "Nearest");
        form.dropdown(tr(session, "Player"), shownTargets, 0).dropdown(tr(session, "Teleport mode"), modeLabels, 0);
        session.showForm(form, [&session, targets](const json::Value *values) {
            if (values == nullptr || !values->isArray() || values->mArray.size() < 2) {
                return;
            }
            const auto &target = *values->mArray[0];
            const auto &mode = *values->mArray[1];
            if (!target.isNumber() || !mode.isNumber() || target.mNumber < 0 || mode.mNumber < 0) {
                return;
            }
            const auto targetIndex = static_cast<size_t>(target.mNumber);
            const auto modeIndex = static_cast<size_t>(mode.mNumber);
            if (targetIndex >= targets.size()) {
                return;
            }
            const auto selected = modeIndex < kModeLabels.size() ? static_cast<TeleportMode>(modeIndex)
                                                                 : TeleportMode::Normal;
            teleportToPlayer(session, targets[targetIndex], selected);
        });
    }
};

SOLAR_COMMAND(PlayerTPCommand);

}
}
