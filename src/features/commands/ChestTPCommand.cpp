#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Teleporter.h"
#include "solar/interface/module/Translate.h"

#include <set>

namespace solar {
namespace {

const std::set<std::string> kChestNames = {"minecraft:chest", "minecraft:trapped_chest", "minecraft:ender_chest"};

void teleportToChest(ModuleContext &session, TeleportMode mode) {
    const auto chest = session.teleporter().teleportToNearestBlock(
        [](const std::string &name) {
            return kChestNames.count(name) != 0;
        },
        mode);
    if (!chest) {
        if (session.teleporter().lastTargetUnreachable()) {
            session.message(chat::failure(tr(session, "No reachable chest was found in the loaded chunks.")));
            return;
        }
        session.message(chat::failure(tr(session, "No safe chest was found in the loaded chunks.")));
        return;
    }
    const auto green = chat::green();
    const auto position = chat::highlight(std::to_string(chest->x) + ", " + std::to_string(chest->y) + ", " +
                                          std::to_string(chest->z));
    const std::string pattern = isTweenMode(mode) ? SOLAR_TEXT("Tweening to chest at {0}.")
                                                     : SOLAR_TEXT("Teleported to chest at {0}.");
    session.message(green + trf(session, pattern, {position + green}));
}

class ChestTPCommand final : public Command {
public:
    ChestTPCommand() : Command({"chesttp", {}, "Teleports you to the nearest safe chest", "[normal|tween|safe_tween]"}) {
    }

    void execute(CommandContext &context) override {
        auto &session = context.session();
        if (context.count() == 0) {
            MenuForm menu("ChestTP");
            menu.body(tr(session, "Choose the teleport mode."))
                .button(tr(session, "Normal"))
                .button(tr(session, "Tween"))
                .button(tr(session, "Safe Tween"));
            session.showMenu(menu, [&session](size_t button) {
                teleportToChest(session, static_cast<TeleportMode>(button));
            });
            return;
        }
        const auto mode = parseTeleportMode(context.argument(0));
        if (!mode) {
            throw CommandUsageError("unknown teleport mode");
        }
        teleportToChest(session, *mode);
    }
};

SOLAR_COMMAND(ChestTPCommand);

}
}
