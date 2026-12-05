#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/ActorEventPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr uint8_t kHurtEvent = 2;

class NoHurtCam final : public Module {
public:
    NoHurtCam()
        : Module({"no_hurt_cam", "NoHurtCam", ModuleCategory::Visual, "Removes the camera shake when you take damage."}) {
        onServerPacket<ActorEventPacket>([](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId == event.context().world().player().runtimeId && packet.mEventId == kHurtEvent) {
                event.cancel();
            }
        });
    }
};

SOLAR_MODULE(NoHurtCam);

}
}
