#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/Translate.h"

#include <string>

namespace solar {
namespace {

class DisableAllCommand final : public Command {
public:
    DisableAllCommand() : Command({"disableall", {}, "disable every enabled module", ""}) {
    }

    void execute(CommandContext &context) override {
        auto &modules = context.modules();
        int disabled = 0;
        for (auto *module : modules.modules()) {
            if (!modules.isEnabled(*module)) {
                continue;
            }
            modules.setEnabled(*module, false);
            if (!modules.isEnabled(*module)) {
                ++disabled;
            }
        }
        if (disabled == 0) {
            context.reply(chat::gray() + tr(context.session(), "No module was enabled."));
            return;
        }
        context.reply(chat::green() + trf(context.session(), "Disabled {0} modules.",
                                          {chat::code('6') + std::to_string(disabled) + chat::green()}));
    }
};

SOLAR_COMMAND(DisableAllCommand);

}
}
