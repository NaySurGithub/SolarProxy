#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kMinimumMove = 0.0001f;
constexpr double kSprintBoost = 1.6;
constexpr int kAntiKickInterval = 40;
constexpr float kAntiKickDrop = 0.04f;
constexpr float kGlideFall = 0.06f;
constexpr float kBoatGravity = 0.04f;
constexpr float kBoatDrag = 0.98f;
constexpr float kMaximumFall = 3.0f;
const std::string kLook = "Look";
const std::string kFlat = "Flat";
const std::string kHover = "Hover";
const std::string kGlide = "Glide";
const std::string kFall = "Fall";

bool hasFlag(const PlayerAuthInputPacket &input, PlayerAuthInputData flag) {
    return input.hasInputFlag(static_cast<int32_t>(flag));
}

bool isBoat(const std::string &identifier) {
    return identifier == "minecraft:boat" || identifier == "minecraft:chest_boat";
}

class BoatFly final : public Module {
public:
    BoatFly()
        : Module({"boat_fly", "BoatFly", ModuleCategory::Movement,
                  "Fly with the boat you ride: move where you look, jump to rise.", false, {"bfly"}}),
          speed_(decimal("speed", "Speed", 1.0, 0.1, 5.0, 0.1)),
          vertical_(decimal("vertical", "Rise Speed", 0.5, 0.1, 2.0, 0.1)),
          mode_(choice("mode", "Direction", {kLook, kFlat}, kLook)),
          idle_(choice("idle", "Idle", {kHover, kGlide, kFall}, kHover)),
          sprintBoost_(toggle("sprint_boost", "Sprint Boost", true)),
          antiKick_(toggle("anti_kick", "Anti Kick", true)),
          ignoreCorrections_(toggle("ignore_corrections", "Ignore Server Corrections", true)),
          noclip_(toggle("noclip", "NoClip", false)) {
        noclip_.setHint("Moves the boat through blocks; the server may still pull it back");
        mode_.setHint("Look flies where you look, Flat stays level");
        idle_.setHint("With no key held: stay put, sink slowly, or fall");
        sprintBoost_.setHint("Sprinting multiplies the speed by 1.6");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            fly(event.context(), packet);
        });
        onServerPacket<MoveActorAbsolutePacket>([this](MoveActorAbsolutePacket &packet, PacketEvent &event) {
            if (shouldIgnore(static_cast<uint64_t>(packet.mRuntimeActorId)) && !packet.mTeleported) {
                event.cancel();
            }
        });
        onClientPacket<MoveActorAbsolutePacket>([this](MoveActorAbsolutePacket &packet, PacketEvent &) {
            if (boat_ != 0 && static_cast<uint64_t>(packet.mRuntimeActorId) == boat_) {
                position_ = packet.mPosition;
            }
        });
        onServerPacket<SetActorMotionPacket>([this](SetActorMotionPacket &packet, PacketEvent &event) {
            if (shouldIgnore(packet.mRuntimeActorId)) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &) override {
        forget();
    }

    void onDisable(ModuleContext &context) override {
        stop(context);
        forget();
    }

private:
    bool shouldIgnore(uint64_t runtimeId) const {
        return ignoreCorrections_.value() && boat_ != 0 && runtimeId == boat_;
    }

    void forget() {
        boat_ = 0;
        boatUniqueId_ = 0;
        ticks_ = 0;
        fall_ = 0.0f;
        position_.reset();
    }

    void stop(ModuleContext &context) const {
        if (boat_ == 0) {
            return;
        }
        SetActorMotionPacket packet;
        packet.mRuntimeActorId = boat_;
        packet.mMotion = {0.0f, 0.0f, 0.0f};
        packet.mTick = 0;
        context.sendToPlayer(packet);
    }

    uint64_t boatRuntimeId(ModuleContext &context, int64_t uniqueId) {
        if (uniqueId == boatUniqueId_ && boat_ != 0 && context.world().entity(boat_) != nullptr) {
            return boat_;
        }
        boatUniqueId_ = uniqueId;
        fall_ = 0.0f;
        position_.reset();
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (entity.uniqueId == uniqueId) {
                if (isBoat(entity.identifier)) {
                    position_ = entity.position;
                }
                return isBoat(entity.identifier) ? runtimeId : 0;
            }
        }
        return 0;
    }

    void fly(ModuleContext &context, const PlayerAuthInputPacket &input) {
        if (!ridingVehicle(input)) {
            stop(context);
            forget();
            return;
        }
        boat_ = boatRuntimeId(context, input.mPredictedVehicle);
        if (boat_ == 0) {
            return;
        }
        const float yaw = input.mHasVehicleRotation ? input.mVehicleRotationY : input.mRotation.y;
        const float pitch = input.mRotation.x;
        const float moveX = input.mMotionX;
        const float moveZ = input.mMotionY;
        double speed = speed_.value();
        if (sprintBoost_.value() &&
            (hasFlag(input, PlayerAuthInputData::Sprinting) || hasFlag(input, PlayerAuthInputData::SprintDown))) {
            speed *= kSprintBoost;
        }
        const bool moving = moveX * moveX + moveZ * moveZ > kMinimumMove;
        Vector3f motion{0.0f, 0.0f, 0.0f};
        bool vertical = false;
        if (moving) {
            const auto direction = movementDirection(yaw, moveX, moveZ);
            double horizontal = speed;
            if (mode_.value() == kLook && moveZ > 0.0f) {
                const double pitchRadians = pitch * kPi / 180.0;
                horizontal = speed * std::cos(pitchRadians);
                motion.y = static_cast<float>(-std::sin(pitchRadians) * speed * moveZ);
                vertical = std::abs(motion.y) > kMinimumMove;
            }
            motion.x = static_cast<float>(direction.x * horizontal);
            motion.z = static_cast<float>(direction.z * horizontal);
        }
        if (hasFlag(input, PlayerAuthInputData::Jumping) || hasFlag(input, PlayerAuthInputData::JumpDown) ||
            hasFlag(input, PlayerAuthInputData::WantUp)) {
            motion.y = static_cast<float>(vertical_.value());
            vertical = true;
        }
        if (vertical) {
            fall_ = 0.0f;
        } else if (idle_.value() == kFall) {
            fall_ = std::min(kMaximumFall, (fall_ + kBoatGravity) * kBoatDrag);
            motion.y = -fall_;
        } else {
            fall_ = 0.0f;
            motion.y = idle_.value() == kGlide ? -kGlideFall : 0.0f;
        }
        if (antiKick_.value() && ++ticks_ % kAntiKickInterval == 0 && motion.y >= 0.0f) {
            motion.y = -kAntiKickDrop;
        }
        if (noclip_.value() && position_) {
            moveThrough(context, motion, yaw, input);
            return;
        }
        SetActorMotionPacket packet;
        packet.mRuntimeActorId = boat_;
        packet.mMotion = motion;
        packet.mTick = static_cast<uint64_t>(input.mTick);
        context.sendToPlayer(packet);
    }

    void moveThrough(ModuleContext &context, const Vector3f &motion, float yaw, const PlayerAuthInputPacket &input) {
        SetActorMotionPacket still;
        still.mRuntimeActorId = boat_;
        still.mMotion = {0.0f, 0.0f, 0.0f};
        still.mTick = static_cast<uint64_t>(input.mTick);
        context.sendToPlayer(still);
        position_->x += motion.x;
        position_->y += motion.y;
        position_->z += motion.z;
        MoveActorAbsolutePacket move;
        move.mRuntimeActorId = static_cast<int64_t>(boat_);
        move.mPosition = *position_;
        move.mRotation = {0.0f, yaw, yaw};
        move.mTeleported = true;
        context.sendToPlayer(move);
    }

    DecimalSetting &speed_;
    DecimalSetting &vertical_;
    ChoiceSetting &mode_;
    ChoiceSetting &idle_;
    ToggleSetting &sprintBoost_;
    ToggleSetting &antiKick_;
    ToggleSetting &ignoreCorrections_;
    ToggleSetting &noclip_;
    uint64_t boat_ = 0;
    int64_t boatUniqueId_ = 0;
    int ticks_ = 0;
    float fall_ = 0.0f;
    std::optional<Vector3f> position_;
};

SOLAR_MODULE(BoatFly);

}
}
