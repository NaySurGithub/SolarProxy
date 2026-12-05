#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Teleporter.h"
#include "solar/interface/module/Translate.h"

#include <cmath>
#include <stdexcept>

namespace solar {
namespace {

double coordinate(const std::string &text) {
    try {
        size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size()) {
            throw CommandUsageError("invalid coordinate");
        }
        return value;
    } catch (const std::logic_error &) {
        throw CommandUsageError("invalid coordinate");
    }
}

class TeleportCommand final : public Command {
public:
    TeleportCommand() : Command({"teleport", {"tp"}, "Teleports you to specific coordinates", "<x> <y> <z>"}) {
    }

    void execute(CommandContext &context) override {
        const Position destination{coordinate(context.argument(0)), coordinate(context.argument(1)),
                                   coordinate(context.argument(2))};
        if (!context.session().teleporter().teleport(destination)) {
            context.error(tr(context.session(), "The teleport coordinates are invalid."));
            return;
        }
        const auto green = chat::green();
        context.reply(green + trf(context.session(), "Teleporting to {0}.",
                                  {chat::highlight(chat::decimal(destination.x) + ", " + chat::decimal(destination.y) +
                                                   ", " + chat::decimal(destination.z)) +
                                   green}));
    }
};

SOLAR_COMMAND(TeleportCommand);

}
}
