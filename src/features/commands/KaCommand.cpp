#include "solar/core/ChatStyle.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class KaCommand final : public Command {
public:
    KaCommand() : Command({"ka", {}, "Toggles kill aura directly", ""}) {
    }

    void execute(CommandContext &context) override {
        auto &modules = context.modules();
        auto *killAura = modules.find("kill_aura");
        if (killAura == nullptr) {
            context.error(tr(context.session(), "KillAura is not available."));
            return;
        }
        const bool enabled = !modules.isEnabled(*killAura);
        modules.setEnabled(*killAura, enabled);
        const auto language = context.session().language();
        context.reply(enabled ? chat::moduleEnabled(killAura->info().name, language)
                              : chat::moduleDisabled(killAura->info().name, language));
    }
};

SOLAR_COMMAND(KaCommand);

}
}
