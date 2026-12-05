#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace solar {
namespace {

constexpr float kMoving = 0.01f;

bool moving(const PlayerAuthInputPacket &input) {
    return std::abs(input.mMotionX) > kMoving || std::abs(input.mMotionY) > kMoving;
}

Vector3f toVector(const CombatVec &value) {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
}

class FreeLook final : public Module {
public:
    FreeLook()
        : Module({"free_look",
                  "FreeLook",
                  ModuleCategory::Visual,
                  "Orbits the camera around you while your body keeps facing the same way",
                  false,
                  {"fl"}}),
          distance_(decimal("distance", "Distance", 4.0, 1.0, 12.0, 0.5)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &event) {
            event.context().automation().camera.release(event.context(), CameraOwner::FreeLook);
            engaged_ = false;
        });
    }

    void onEnable(ModuleContext &) override {
        engaged_ = false;
    }

    void onDisable(ModuleContext &context) override {
        if (!engaged_) {
            return;
        }
        engaged_ = false;
        if (!context.automation().camera.release(context, CameraOwner::FreeLook)) {
            return;
        }
        const auto &player = context.world().player();
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
        move.mPosition = player.position;
        move.mRotation = {static_cast<float>(bodyPitch_), static_cast<float>(bodyYaw_), static_cast<float>(bodyYaw_)};
        move.mMode = MovePlayerMode::HeadRotation;
        move.mOnGround = player.onGround;
        move.mTick = player.tick;
        context.sendToPlayer(move);
    }

private:
    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        auto &camera = context.automation().camera;
        if (engaged_ && !camera.ownedBy(CameraOwner::FreeLook)) {
            engaged_ = false;
        }
        if (!camera.availableTo(CameraOwner::FreeLook) || moduleEnabled(context, "aim_assist")) {
            camera.release(context, CameraOwner::FreeLook);
            engaged_ = false;
            return false;
        }
        const double viewYaw = input.mRotation.y;
        const double viewPitch = input.mRotation.x;
        if (!engaged_) {
            if (!camera.acquire(context, CameraOwner::FreeLook)) {
                return false;
            }
            bodyYaw_ = viewYaw;
            bodyPitch_ = viewPitch;
            engaged_ = true;
        }
        const CombatVec eye = toCombatVec(input.mPosition);
        placeCamera(context, eye, lookDirection(viewYaw, viewPitch));

        if (moving(input)) {
            bodyYaw_ = viewYaw;
            bodyPitch_ = viewPitch;
            return false;
        }
        input.mRotation = {static_cast<float>(bodyPitch_), static_cast<float>(bodyYaw_), static_cast<float>(bodyYaw_)};
        return true;
    }

    void placeCamera(ModuleContext &context, const CombatVec &eye, const CombatVec &forward) const {
        context.automation().camera.lookAt(context, CameraOwner::FreeLook, toVector(eye - forward * distance_.value()),
                                           toVector(eye + forward));
    }

    DecimalSetting &distance_;
    bool engaged_ = false;
    double bodyYaw_ = 0.0;
    double bodyPitch_ = 0.0;
};

SOLAR_MODULE(FreeLook);

}
}
