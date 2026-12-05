#include "solar/core/ChatStyle.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/SetActorMotionPacket.h"

#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

class Knockback final : public Module {
public:
    Knockback()
        : Module({"knockback", "Knockback", ModuleCategory::Combat, "Scales the knockback you receive.", false,
                  {"kb"}}),
          horizontal_(decimal("horizontal", "Horizontal", 0.0, 0.0, 1000.0, 0.05)),
          vertical_(decimal("vertical", "Vertical", 0.0, 0.0, 1000.0, 0.05)) {
        setArrayInfo({"horizontal", "vertical"}, "/");
        setUsages({"<horizontal|vertical> <amount>"});
        onServerPacket<SetActorMotionPacket>([this](SetActorMotionPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId != event.context().world().player().runtimeId) {
                return;
            }
            packet.mMotion.x *= static_cast<float>(horizontal_.value());
            packet.mMotion.y *= static_cast<float>(vertical_.value());
            packet.mMotion.z *= static_cast<float>(horizontal_.value());
            event.markModified();
        });
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.size() < 2) {
            return false;
        }
        const auto &direction = arguments[0];
        DecimalSetting *setting = nullptr;
        std::string label;
        if (direction == "h" || direction == "horizontal") {
            setting = &horizontal_;
            label = "Horizontal";
        } else if (direction == "v" || direction == "vertical") {
            setting = &vertical_;
            label = "Vertical";
        } else {
            return false;
        }
        double amount = 0.0;
        try {
            amount = std::stod(arguments[1]);
        } catch (const std::exception &) {
            return false;
        }
        std::ostringstream text;
        text << amount;
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, *setting, text.str());
        }
        context.message(chat::code('6') + trf(context, label == "Horizontal" ? "Horizontal Velocity has been set to {0}!" : "Vertical Velocity has been set to {0}!", {chat::code('6') + text.str()}));
        return true;
    }

private:
    DecimalSetting &horizontal_;
    DecimalSetting &vertical_;
};

SOLAR_MODULE(Knockback);

}
}
