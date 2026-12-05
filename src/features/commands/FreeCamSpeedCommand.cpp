#include "solar/core/ChatStyle.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace solar {
namespace {

class FreeCamSpeedCommand final : public Command {
public:
    FreeCamSpeedCommand()
        : Command({"freecamspeed", {}, "Sets the free cam horizontal and vertical speed", "<horizontal> <vertical>"}) {
    }

    void execute(CommandContext &context) override {
        auto &modules = context.modules();
        auto *freeCam = modules.find("free_cam");
        auto *horizontalSetting = freeCam == nullptr ? nullptr : freeCam->findSetting("horizontal");
        auto *verticalSetting = freeCam == nullptr ? nullptr : freeCam->findSetting("vertical");
        if (horizontalSetting == nullptr || verticalSetting == nullptr || context.count() < 2) {
            context.error(trf(context.session(), "Usage: {0}", {"freecamspeed <horizontal> <vertical>"}));
            return;
        }
        double horizontal = 0.0;
        double vertical = 0.0;
        try {
            horizontal = std::clamp(std::stod(context.argument(0)), 0.1, 5.0);
            vertical = std::clamp(std::stod(context.argument(1)), 0.1, 2.0);
        } catch (const std::exception &) {
            context.error(trf(context.session(), "Usage: {0}", {"freecamspeed <horizontal> <vertical>"}));
            return;
        }
        modules.setSetting(*freeCam, *horizontalSetting, std::to_string(horizontal));
        modules.setSetting(*freeCam, *verticalSetting, std::to_string(vertical));
        char text[64];
        std::snprintf(text, sizeof(text), "%.1fx / %.1fx", horizontal, vertical);
        context.reply(chat::code('6') + trf(context.session(), "FreeCam Speed has been set to {0}!", {text}));
    }
};

SOLAR_COMMAND(FreeCamSpeedCommand);

}
}
