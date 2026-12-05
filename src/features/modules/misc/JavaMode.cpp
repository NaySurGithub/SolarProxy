#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"

namespace solar {
namespace {

class JavaMode final : public Module {
public:
    JavaMode()
        : Module({"java_mode", "JavaMode", ModuleCategory::Misc, "Use Java Edition PvP cooldowns for combat modules.",
                  false, {"java"}}),
          charge_(integer("delay_pct", "Attack Charge %", 100, 1, 100)) {
        setForm(chat::gray() + "Uses Java Edition attack cooldowns for combat modules.\n" + chat::gray() +
                    "The cooldown automatically follows the weapon held in your hand.\n" + chat::red() +
                    "Warning: Only use this on Java servers. This will make your attacks slower in killaura, "
                    "autoclicker, and other modules.",
                false);
    }

private:
    IntegerSetting &charge_;
};

SOLAR_MODULE(JavaMode);

}
}
