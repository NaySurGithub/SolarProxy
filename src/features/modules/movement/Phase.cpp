#include "solar/game/world/Abilities.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/UpdateAbilitiesPacket.h"

#include <algorithm>
#include <cmath>

namespace solar {
namespace {

class Phase final : public Module {
public:
    Phase() : Module({"phase", "Phase", ModuleCategory::Movement, "Lets you walk through blocks (noclip)."}) {
        onServerPacket<UpdateAbilitiesPacket>([](UpdateAbilitiesPacket &packet, PacketEvent &event) {
            applyAbilityOverrides(event.context(), packet.mAbilities);
            event.markModified();
        });
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (moduleEnabled(context, "free_cam")) return;
            if (phaseVerticalAllowed(context)) {
                removeInputFlag(packet, PlayerAuthInputData::HorizontalCollision);
                removeInputFlag(packet, PlayerAuthInputData::VerticalCollision);
                event.markModified();
                return;
            }
            if (!packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::HorizontalCollision))) return;
            double sideways = packet.mMotionX;
            double forward = packet.mMotionY;
            const double length = std::hypot(sideways, forward);
            if (length < 0.001) return;
            sideways /= std::max(1.0, length);
            forward /= std::max(1.0, length);
            const double yaw = packet.mRotation.y * 3.14159265358979323846 / 180.0;
            const double step = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::Sprinting)) ? 0.28 : 0.215;
            const float dx = static_cast<float>((sideways * std::cos(yaw) - forward * std::sin(yaw)) * step);
            const float dz = static_cast<float>((forward * std::cos(yaw) + sideways * std::sin(yaw)) * step);
            packet.mPosition.x += dx;
            packet.mPosition.z += dz;
            packet.mDelta.x += dx;
            packet.mDelta.z += dz;
            MovePlayerPacket move;
            move.mRuntimeActorId = static_cast<int64_t>(context.world().player().runtimeId);
            move.mPosition = packet.mPosition;
            move.mRotation = packet.mRotation;
            move.mMode = MovePlayerMode::Normal;
            move.mOnGround = context.world().player().onGround;
            move.mTick = packet.mTick;
            context.sendToPlayer(move);
            removeInputFlag(packet, PlayerAuthInputData::HorizontalCollision);
            event.markModified();
        });
    }

    void onTick(ModuleContext &context) override {
        const bool vertical = phaseVerticalAllowed(context);
        if (vertical != vertical_) {
            vertical_ = vertical;
            updateAbilities(context);
        }
    }

    void onEnable(ModuleContext &context) override {
        vertical_ = phaseVerticalAllowed(context);
        updateAbilities(context);
    }

    void onDisable(ModuleContext &context) override {
        updateAbilities(context);
    }
private:
    bool vertical_ = false;
};

SOLAR_MODULE(Phase);

}
}
