#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

namespace solar {
namespace {

constexpr float kEyeHeight = 1.62f;
constexpr float kLift = 1.09f;

class TapTp final : public Module {
public:
    TapTp() : Module({"tap_tp", "TapTP", ModuleCategory::Movement, "toggle tap to teleport"}) {
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            for (const auto &action : packet.mPlayerActions) {
                if (action.mAction != PlayerActionType::StartBreak) {
                    continue;
                }
                const auto &player = event.context().world().player();
                MovePlayerPacket move;
                move.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
                move.mPosition = {static_cast<float>(action.mBlockPosition.x),
                                  static_cast<float>(action.mBlockPosition.y) + kEyeHeight + kLift,
                                  static_cast<float>(action.mBlockPosition.z)};
                move.mRotation = {player.pitch, player.yaw, player.headYaw};
                move.mMode = MovePlayerMode::Teleport;
                move.mOnGround = false;
                move.mTeleportationCause = MovePlayerTeleportationCause::Command;
                move.mTick = 0;
                event.context().sendToPlayer(move);
                return;
            }
        });
    }
};

SOLAR_MODULE(TapTp);

}
}
