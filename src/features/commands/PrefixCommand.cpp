#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class PrefixCommand final : public Command {
public:
    PrefixCommand() : Command({"prefix", {}, "Changes the prefix that starts Solar commands", "<prefix>"}) {
    }

    void execute(CommandContext &context) override {
        const auto &prefix = context.argument(0);
        context.modules().config().setCommandPrefix(prefix);
        context.session().refreshCommands();
        const auto accent = chat::accent();
        context.reply(accent + trf(context.session(),
                                   "Your command prefix has been set to {0}! You can now run commands using: {1}",
                                   {prefix, prefix + "help"}));
    }
};

SOLAR_COMMAND(PrefixCommand);

}
}
