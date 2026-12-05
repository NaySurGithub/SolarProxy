#include "solar/interface/module/Automation.h"
#include "solar/interface/module/ModuleRegistry.h"

namespace solar {
namespace {

class Blink final : public Module {
public:
    Blink()
        : Module({"blink", "Blink", ModuleCategory::Movement,
                  "Holds everything you send to the server, then releases it all at once"}) {
    }

    void onEnable(ModuleContext &context) override {
        context.automation().blinking = true;
    }

    void onDisable(ModuleContext &context) override {
        context.automation().blinking = false;
    }
};

SOLAR_MODULE(Blink);

}
}
