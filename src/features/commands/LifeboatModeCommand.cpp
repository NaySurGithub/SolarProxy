#include "solar/core/ChatStyle.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class LifeboatModeCommand final : public Command {
public:
    LifeboatModeCommand() : Command({"lifeboatmode", {}, "Enables the lifeboat disabler", ""}) {
    }

    void execute(CommandContext &context) override {
        auto &modules = context.modules();
        auto *disabler = modules.find("disabler");
        auto *mode = disabler == nullptr ? nullptr : disabler->findSetting("mode");
        if (mode == nullptr) {
            context.error(tr(context.session(), "The disabler is not available."));
            return;
        }
        modules.setSetting(*disabler, *mode, "lifeboat");
        modules.setEnabled(*disabler, true);
        context.reply(chat::code('6') + trf(context.session(), "Disabler has been set to {0}!", {"lifeboat"}));
    }
};

SOLAR_COMMAND(LifeboatModeCommand);

}
}
