#include "solar/game/world/BlockActions.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

namespace solar {
namespace {

constexpr float kMinimumMove = 0.01f;

class AutoSprint final : public Module {
public:
    AutoSprint()
        : Module({"auto_sprint", "AutoSprint", ModuleCategory::Movement,
                  "Sprints automatically while you move forward."}) {
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (packet.mMotionX * packet.mMotionX + packet.mMotionY * packet.mMotionY <= kMinimumMove) {
                return;
            }
            removeInputFlag(packet, PlayerAuthInputData::StopSprinting);
            addInputFlag(packet, PlayerAuthInputData::Sprinting);
            addInputFlag(packet, PlayerAuthInputData::StartSprinting);
            event.markModified();
        });
    }
};

SOLAR_MODULE(AutoSprint);

}
}
