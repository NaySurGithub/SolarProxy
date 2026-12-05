#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/LevelEventPacket.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int32_t kSimTimeScale = 3007;
constexpr double kMinimumSpeed = 0.1;
constexpr double kMaximumSpeed = 25.0;

void sendScale(ModuleContext &context, float scale) {
    LevelEventPacket packet;
    packet.mEventId = kSimTimeScale;
    packet.mPosition = {scale, 0.0f, 0.0f};
    packet.mData = 0;
    context.sendToPlayer(packet);
}

void applyGameSpeed(ModuleContext &context, double speed) {
    if (std::isnan(speed) || std::isinf(speed)) {
        speed = 1.0;
    }
    speed = std::clamp(speed, kMinimumSpeed, kMaximumSpeed);
    sendScale(context, 1.0f);
    sendScale(context, static_cast<float>(speed));
}

class Timer final : public Module {
public:
    Timer()
        : Module({"timer", "Timer", ModuleCategory::Misc, "Changes how fast the client ticks the game."}),
          amount_(decimal("amount", "Speed", 1.0, kMinimumSpeed, kMaximumSpeed, 0.1)) {
        setArrayInfo({"amount"});
        setUsages({"<speed>"});
        setForm(chat::gray() + "Timer changes how fast the client ticks the game.\n" + chat::gray() + chat::red() +
                    "1.0 is normal speed" + chat::gray() + " - high values are very obvious to anticheats.\n" +
                    chat::gray() + "Shortcuts: " + chat::code('6') + ".timer <0.1-25>" + chat::gray() + ", " +
                    chat::code('6') + ".timer off",
                false);
    }

    void onEnable(ModuleContext &context) override {
        applyGameSpeed(context, amount_.value());
    }

    void onDisable(ModuleContext &context) override {
        applyGameSpeed(context, 1.0);
    }

    void onSettingsChanged(ModuleContext &context) override {
        applyGameSpeed(context, amount_.value());
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        double speed = 0.0;
        try {
            size_t used = 0;
            speed = std::stod(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        speed = std::round(std::clamp(speed, kMinimumSpeed, kMaximumSpeed) * 10000.0) / 10000.0;
        std::ostringstream text;
        text << speed;
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, amount_, text.str());
            host->setEnabled(*this, true);
        }
        context.message(chat::code('6') + trf(context, "{0} has been set to {1}!", {"Timer", chat::code('6') + text.str()}));
        return true;
    }

private:
    DecimalSetting &amount_;
};

SOLAR_MODULE(Timer);

}
}
