#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/SetActorDataPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr int64_t kOnFireFlag = int64_t{1} << 0;

class NoFire final : public Module {
public:
    NoFire()
        : Module({"no_fire", "NoFire", ModuleCategory::Visual, "Hides the fire overlay when you are burning."}) {
        onServerPacket<SetActorDataPacket>([](SetActorDataPacket &packet, PacketEvent &event) {
            if (static_cast<uint64_t>(packet.mRuntimeActorId) != event.context().world().player().runtimeId) {
                return;
            }
            for (auto &entry : packet.mMetadata.mEntries) {
                if (entry.mId == kEntityFlagsKey && (entry.mLongValue & kOnFireFlag) != 0) {
                    entry.mLongValue &= ~kOnFireFlag;
                    event.markModified();
                }
            }
        });
    }
};

SOLAR_MODULE(NoFire);

}
}
