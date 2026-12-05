#include "solar/interface/command/Command.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class RelogCommand final : public Command {
public:
    RelogCommand() : Command({"relog", {}, "Reconnect to the current server", ""}) {
    }

    void execute(CommandContext &context) override {
        if (!context.session().relog()) {
            context.error(tr(context.session(),
                             "Unable to reconnect: a relog is already running or the client is not connected"));
        }
    }
};

SOLAR_COMMAND(RelogCommand);

}
}
