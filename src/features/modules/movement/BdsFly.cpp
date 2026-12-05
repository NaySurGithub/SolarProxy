#include "BdsSupport.h"

namespace solar {
namespace {
class BdsFly final : public bds_support::BdsSupport {
public:
    BdsFly() : BdsSupport({"bds_fly", "BdsFly", ModuleCategory::Movement,
                          chat::red() + "WORK FOR REALMS/FRIENDS WORLDS/BDS SERVERS", false, {"bdsfly"}}) {
        onLateClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &, PacketEvent &event) {
            updatePlatform(event.context());
        });
    }
    void onTick(ModuleContext &context) override { updatePlatform(context); }
};
SOLAR_MODULE(BdsFly);
}
}
