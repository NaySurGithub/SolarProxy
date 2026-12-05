#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

namespace solar {
namespace {

constexpr int32_t kFullRain = 65535;

class FakeRain final : public Module {
public:
    FakeRain() : Module({"fake_rain", "FakeRain", ModuleCategory::Visual,
                        "Makes it rain on your client without changing the server weather."}) {
        onServerPacket<LevelEventPacket>([](LevelEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId == Weather::kStopRaining || packet.mEventId == Weather::kStartRaining) {
                packet.mEventId = Weather::kStartRaining;
                packet.mData = kFullRain;
                event.markModified();
            }
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &packet, PacketEvent &event) {
            packet.mRainLevel = 1.0f;
            event.markModified();
            applied_ = false;
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) { applied_ = false; });
        onServerPacket<RespawnPacket>([this](RespawnPacket &, PacketEvent &) { applied_ = false; });
    }

    void onEnable(ModuleContext &context) override {
        if (auto *host = context.moduleHost()) {
            if (auto *antiWeather = host->find("anti_weather")) {
                if (host->isEnabled(*antiWeather)) host->setEnabled(*antiWeather, false);
            }
        }
        applied_ = false;
        apply(context);
    }

    void onDisable(ModuleContext &context) override {
        applied_ = false;
        if (!context.world().player().initialized) return;
        const auto rain = context.world().weather().rain;
        send(context, rain ? Weather::kStartRaining : Weather::kStopRaining, rain.value_or(0));
    }

    void onTick(ModuleContext &context) override {
        if (!applied_) apply(context);
    }

private:
    static void send(ModuleContext &context, int32_t eventId, int32_t data) {
        LevelEventPacket packet;
        packet.mEventId = eventId;
        packet.mData = data;
        packet.mPosition = context.world().player().position;
        context.sendToPlayer(packet);
    }

    void apply(ModuleContext &context) {
        if (!context.world().player().initialized) return;
        send(context, Weather::kStartRaining, kFullRain);
        applied_ = true;
    }

    bool applied_ = false;
};

SOLAR_MODULE(FakeRain);

}
}
