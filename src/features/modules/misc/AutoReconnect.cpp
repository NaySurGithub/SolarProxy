#include "solar/interface/module/ModuleRegistry.h"

namespace solar {
namespace {

class AutoReconnect final : public Module {
public:
    AutoReconnect()
        : Module({"auto_reconnect", "AutoReconnect", ModuleCategory::Misc,
                  "Keeps you in game when a server kicks you and lets you reconnect in one click.", false, {"ar"}}) {
    }
};

SOLAR_MODULE(AutoReconnect);

}
}
