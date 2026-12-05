#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/RespawnPacket.h"

namespace solar {
namespace {

constexpr int32_t kNoFace = -1;

class InstaRespawn final : public Module {
public:
    InstaRespawn()
        : Module({"insta_respawn", "InstaRespawn", ModuleCategory::Player,
                  "Respawns you as soon as you die, without the death screen button."}) {
        onServerPacket<RespawnPacket>([](RespawnPacket &packet, PacketEvent &event) {
            if (packet.mState != RespawnPacket::State::ServerSearching) {
                return;
            }
            auto &context = event.context();
            const auto runtimeId = context.world().player().runtimeId;
            RespawnPacket ready;
            ready.mPosition = {0.0f, 0.0f, 0.0f};
            ready.mState = RespawnPacket::State::ClientReady;
            ready.mRuntimeActorId = runtimeId;
            context.sendToServer(ready);
            PlayerActionPacket action;
            action.mRuntimeActorId = static_cast<int64_t>(runtimeId);
            action.mAction = PlayerActionType::Respawn;
            action.mFace = kNoFace;
            context.sendToServer(action);
            context.flushServer();
        });
    }
};

SOLAR_MODULE(InstaRespawn);

}
}
