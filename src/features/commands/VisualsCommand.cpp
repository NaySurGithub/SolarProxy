#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/Translate.h"

#include <cctype>
#include <string>

namespace solar {
namespace {

std::string lower(std::string value) {
    for (auto &character : value) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

class VisualsCommand final : public Command {
public:
    VisualsCommand()
        : Command({"visuals", {}, "Turns the Solar Visuals pack on or off for this server", "[on|off]"}) {
    }

    void execute(CommandContext &context) override {
        auto &config = context.modules().config();
        const auto &session = context.session();
        const auto server = context.session().serverAddress();
        if (context.count() == 0) {
            const bool disabled = config.visualsDisabled(server);
            context.reply(chat::code('6') +
                          trf(session, "Solar Visuals is {0} on {1}.",
                              {(disabled ? chat::red() + tr(session, "off") : chat::green() + tr(session, "on")) +
                                   chat::code('6'),
                               chat::white() + server + chat::code('6')}));
            return;
        }
        const auto action = lower(context.argument(0));
        if (action != "on" && action != "off") {
            throw CommandUsageError("Unknown action");
        }
        const bool disable = action == "off";
        if (config.visualsDisabled(server) == disable) {
            context.reply(chat::code('e') + trf(session, "Solar Visuals is already {0} on this server.",
                                                {tr(session, action)}));
            return;
        }
        config.setVisualsDisabled(server, disable);
        context.reply(chat::code('6') +
                      trf(session, "Solar Visuals is now {0} on {1}. Leave and join again to apply it.",
                          {(disable ? chat::red() + tr(session, "off") : chat::green() + tr(session, "on")) +
                               chat::code('6'),
                           chat::white() + server + chat::code('6')}));
    }
};

SOLAR_COMMAND(VisualsCommand);

}
}
