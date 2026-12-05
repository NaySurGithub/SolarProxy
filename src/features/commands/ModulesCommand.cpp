#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cctype>

namespace solar {
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

class ModulesCommand final : public Command {
public:
    ModulesCommand() : Command({"modules", {"mods"}, "Lists every module and whether it is enabled", "[category]"}) {
    }

    void execute(CommandContext &context) override {
        const auto filter = context.count() == 0 ? std::string() : lower(context.argument(0));
        const auto accent = chat::accent();
        std::string text = accent + "------" + tr(context.session(), "Modules") + "------";
        size_t shown = 0;
        for (auto *module : context.modules().modules()) {
            const auto &info = module->info();
            const auto category = std::string(toString(info.category));
            if (!filter.empty() && category != filter) {
                continue;
            }
            const bool enabled = context.modules().isEnabled(*module);
            text += "\n" + accent + "> " + (enabled ? chat::green() : chat::red()) + info.name + chat::gray() + " (" +
                    category + ")";
            ++shown;
        }
        if (shown == 0) {
            context.error(filter.empty() ? tr(context.session(), "No module is available.")
                                         : trf(context.session(), "No module in category {0}.", {filter}));
            return;
        }
        context.reply(text);
    }
};

SOLAR_COMMAND(ModulesCommand);

}
}
