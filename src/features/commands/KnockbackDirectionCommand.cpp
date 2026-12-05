#include "solar/core/ChatStyle.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"

#include <sstream>
#include <string>

namespace solar {
namespace {

constexpr const char *kUsage = "knockbackdirection <horizontal|h|vertical|v> <amount>";

class KnockbackDirectionCommand final : public Command {
public:
    KnockbackDirectionCommand()
        : Command({"knockbackdirection", {"kbdirection"}, "Sets the knockback horizontal or vertical velocity",
                   "<horizontal|h|vertical|v> <amount>"}) {
    }

    void execute(CommandContext &context) override {
        auto &modules = context.modules();
        auto *knockback = modules.find("knockback");
        if (knockback == nullptr || context.count() < 2) {
            context.error(trf(context.session(), "Usage: {0}", {kUsage}));
            return;
        }
        const auto &direction = context.argument(0);
        const bool horizontal = direction == "h" || direction == "horizontal";
        if (!horizontal && direction != "v" && direction != "vertical") {
            context.error(trf(context.session(), "Usage: {0}", {kUsage}));
            return;
        }
        auto *setting = knockback->findSetting(horizontal ? "horizontal" : "vertical");
        double amount = 0.0;
        try {
            amount = std::stod(context.argument(1));
        } catch (const std::exception &) {
            context.error(trf(context.session(), "Usage: {0}", {kUsage}));
            return;
        }
        std::ostringstream text;
        text << amount;
        modules.setSetting(*knockback, *setting, text.str());
        context.reply(chat::code('6') + trf(context.session(),
                                            horizontal ? "Horizontal Velocity has been set to {0}!"
                                                       : "Vertical Velocity has been set to {0}!",
                                            {text.str()}));
    }
};

SOLAR_COMMAND(KnockbackDirectionCommand);

}
}
