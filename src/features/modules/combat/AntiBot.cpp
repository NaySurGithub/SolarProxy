#include "solar/interface/module/ModuleRegistry.h"

namespace solar {
namespace {

class AntiBot final : public Module {
public:
    AntiBot()
        : Module({"anti_bot", "AntiBot", ModuleCategory::Combat, "Ignores invisible and tiny combat entities."}) {
    }
};

SOLAR_MODULE(AntiBot);

}
}
