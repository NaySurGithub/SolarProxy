#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/LevelEventPacket.h"

#include <cstdint>

namespace solar {
namespace {

class AntiWeather final : public Module {
public:
    AntiWeather() : Module({"anti_weather", "AntiWeather", ModuleCategory::Visual, "Keeps rain and storms hidden."}) {
        onServerPacket<LevelEventPacket>([](LevelEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId == Weather::kStartRaining || packet.mEventId == Weather::kStartThunderstorm) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        if (auto *host = context.moduleHost()) {
            if (auto *fakeRain = host->find("fake_rain")) {
                if (host->isEnabled(*fakeRain)) host->setEnabled(*fakeRain, false);
            }
        }
        send(context, Weather::kStopRaining, 0);
        send(context, Weather::kStopThunderstorm, 0);
    }

    void onDisable(ModuleContext &context) override {
        const auto &weather = context.world().weather();
        if (weather.rain) {
            send(context, Weather::kStartRaining, *weather.rain);
        }
        if (weather.thunder) {
            send(context, Weather::kStartThunderstorm, *weather.thunder);
        }
    }

private:
    static void send(ModuleContext &context, int32_t eventId, int32_t data) {
        LevelEventPacket packet;
        packet.mEventId = eventId;
        packet.mPosition = context.world().player().position;
        packet.mData = data;
        context.sendToPlayer(packet);
    }
};

SOLAR_MODULE(AntiWeather);

}
}
