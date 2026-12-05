#include "solar/core/ChatStyle.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class NickClearCommand final : public Command {
public:
    NickClearCommand() : Command({"nickclear", {}, "clear your nickname", ""}) {
    }

    void execute(CommandContext &context) override {
        auto *host = context.session().moduleHost();
        auto *module = host == nullptr ? nullptr : host->find("nickname");
        if (module == nullptr) {
            return;
        }
        for (const auto &setting : module->settings()) {
            if (setting->key() == "value") {
                host->setSetting(*module, *setting, "");
            }
        }
        if (host->isEnabled(*module)) {
            host->setEnabled(*module, false);
        }
        context.reply(chat::code('6') + tr(context.session(), "Your nickname has been cleared."));
    }
};

SOLAR_COMMAND(NickClearCommand);

}
}
