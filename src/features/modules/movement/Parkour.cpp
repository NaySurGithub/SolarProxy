#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <cmath>
#include <cstdint>

namespace solar {
namespace {

constexpr float kJumpVelocity = 0.42f;
constexpr double kHalfWidth = 0.3;
constexpr double kProbeDepth = 0.5;
constexpr double kMovingSquared = 0.0001;

class Parkour final : public Module {
public:
    Parkour()
        : Module({"parkour", "Parkour", ModuleCategory::Movement, "Automatically jumps at the edges of blocks.", false,
                  {"pk"}}),
          edgeDistance_(decimal("edge_distance", "Edge Distance", 0.001, 0.001, 0.1, 0.001)) {
        edgeDistance_.setHint("How far from the edge you jump");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (jump(event.context(), packet)) event.markModified();
        });
    }

private:
    bool jump(ModuleContext &context, PlayerAuthInputPacket &packet) const {
        const auto &player = context.world().player();
        const auto has = [&packet](PlayerAuthInputData flag) { return packet.hasInputFlag(static_cast<int32_t>(flag)); };
        if (!player.onGround || has(PlayerAuthInputData::Jumping) || has(PlayerAuthInputData::JumpDown) ||
            has(PlayerAuthInputData::SneakDown) || has(PlayerAuthInputData::Sneaking)) {
            return false;
        }
        if (packet.mDelta.x * packet.mDelta.x + packet.mDelta.z * packet.mDelta.z < kMovingSquared) return false;
        const auto feet = player.feetPosition();
        const double half = kHalfWidth - edgeDistance_.value();
        const double y = feet.y - kProbeDepth;
        for (const double dx : {-half, 0.0, half}) {
            for (const double dz : {-half, 0.0, half}) {
                if (solidAt(context, {feet.x + dx, y, feet.z + dz})) return false;
            }
        }
        SetActorMotionPacket motion;
        motion.mRuntimeActorId = player.runtimeId;
        motion.mMotion = {packet.mDelta.x, kJumpVelocity, packet.mDelta.z};
        motion.mTick = static_cast<uint64_t>(player.tick);
        context.sendToPlayer(motion);
        addInputFlag(packet, PlayerAuthInputData::StartJumping);
        addInputFlag(packet, PlayerAuthInputData::Jumping);
        return true;
    }

    DecimalSetting &edgeDistance_;
};

SOLAR_MODULE(Parkour);

}
}
