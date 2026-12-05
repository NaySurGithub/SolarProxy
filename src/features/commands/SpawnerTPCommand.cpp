#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Teleporter.h"
#include "solar/interface/module/Translate.h"

#include <set>

namespace solar {
namespace {

const std::set<std::string> kSpawnerNames = {"minecraft:mob_spawner", "minecraft:trial_spawner"};

class SpawnerTPCommand final : public Command {
public:
    SpawnerTPCommand() : Command({"spawnertp", {"stp"}, "Teleports you to the nearest safe spawner", ""}) {
    }

    void execute(CommandContext &context) override {
        const auto spawner = context.session().teleporter().teleportToNearestBlock(
            [](const std::string &name) {
                return kSpawnerNames.count(name) != 0;
            },
            TeleportMode::Normal);
        if (!spawner) {
            context.error(tr(context.session(), "No safe spawner was found in the loaded chunks."));
            return;
        }
        const auto green = chat::green();
        context.reply(green + trf(context.session(), "Teleported to spawner at {0}.",
                                  {chat::highlight(std::to_string(spawner->x) + ", " + std::to_string(spawner->y) +
                                                   ", " + std::to_string(spawner->z)) +
                                   green}));
    }
};

SOLAR_COMMAND(SpawnerTPCommand);

}
}
