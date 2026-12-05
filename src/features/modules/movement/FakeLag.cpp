#include "solar/interface/module/ModuleRegistry.h"

namespace solar {
namespace {

class FakeLag final : public Module {
public:
    FakeLag()
        : Module({"fake_lag", "FakeLag", ModuleCategory::Movement,
                  "Buffers outgoing gameplay packets and releases them periodically."}),
          delay_(integer("delay", "Delay (ms)", 300, 50, 2000)) {
        setArrayInfo({"delay"});
    }

    void onEnable(ModuleContext &context) override {
        onSettingsChanged(context);
    }

    void onSettingsChanged(ModuleContext &context) override {
        context.automation().fakeLagDelayMs = delay_.value();
    }

    void onDisable(ModuleContext &context) override {
        context.automation().fakeLagDelayMs = 0;
    }

private:
    IntegerSetting &delay_;
};

SOLAR_MODULE(FakeLag);

}
}
