#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/MoveActorDeltaPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kSwingDebounce{75};
constexpr double kMinimumDistance = 1.0;
constexpr double kMaximumDistance = 10.0;
constexpr double kNormalReach = 3.0;
constexpr auto kMisplaceHold = std::chrono::seconds(3);
constexpr double kMisplaceEase = 0.25;

class Reach final : public Module {
public:
    Reach()
        : Module({"reach", "Reach", ModuleCategory::Combat, "Extends the distance at which you can hit entities."}),
          distance_(decimal("distance", "Reach", 1.0, kMinimumDistance, kMaximumDistance, 0.1)),
          misplace_(toggle("misplace", "Misplace", false)) {
        misplace_.setHint("Shows your target closer, so your hits look made at normal distance on video");
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *entity = clientAttackTarget(event.context(), packet)) hold(entity->runtimeId);
        });
        onServerPacket<MoveActorAbsolutePacket>([this](MoveActorAbsolutePacket &packet, PacketEvent &event) {
            if (misplacing(static_cast<uint64_t>(packet.mRuntimeActorId))) event.cancel();
        });
        onServerPacket<MoveActorDeltaPacket>([this](MoveActorDeltaPacket &packet, PacketEvent &event) {
            if (misplacing(packet.mRuntimeActorId)) event.cancel();
        });
        onServerPacket<MovePlayerPacket>([this](MovePlayerPacket &packet, PacketEvent &event) {
            if (misplacing(static_cast<uint64_t>(packet.mRuntimeActorId))) event.cancel();
        });
        setArrayInfo({"distance"});
        setUsages({"<distance>"});
        setForm(chat::gray() + "Reach extends how far you can hit entities.\n" + chat::gray() + "Shortcuts: " +
                    chat::code('6') + ".reach <1-10>" + chat::gray() + ", " + chat::code('6') + ".reach on" +
                    chat::gray() + ", " + chat::code('6') + ".reach off",
                false);
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::MissedSwing))) {
                swing(event.context(), packet.mInteractRotationY, packet.mInteractRotationX);
            }
        });
        onClientPacket<PlayerActionPacket>([this](PlayerActionPacket &packet, PacketEvent &event) {
            if (packet.mAction == PlayerActionType::MissedSwing) {
                const auto &player = event.context().world().player();
                swing(event.context(), player.yaw, player.pitch);
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        release(context);
    }

    void onTick(ModuleContext &context) override {
        if (target_ == 0) return;
        const auto *entity = context.world().entity(target_);
        if (!misplace_.value() || entity == nullptr || Clock::now() > holdUntil_) {
            release(context);
            return;
        }
        const auto &eye = context.world().player().position;
        const double dx = entity->position.x - eye.x;
        const double dz = entity->position.z - eye.z;
        const double horizontal = std::sqrt(dx * dx + dz * dz);
        const double room = std::max(0.0, distance_.value() - kNormalReach);
        const double wanted = horizontal > 0.0 ? std::clamp(horizontal - kNormalReach, 0.0, room) : 0.0;
        shift_ += (wanted - shift_) * kMisplaceEase;
        Vector3f shown = entity->position;
        if (horizontal > 0.0) {
            shown.x -= static_cast<float>(dx / horizontal * shift_);
            shown.z -= static_cast<float>(dz / horizontal * shift_);
        }
        show(context, *entity, shown);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.empty()) {
            return false;
        }
        double distance = 0.0;
        try {
            size_t used = 0;
            distance = std::stod(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        distance = std::clamp(distance, kMinimumDistance, kMaximumDistance);
        std::ostringstream text;
        text << distance;
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, distance_, text.str());
            host->setEnabled(*this, true);
        }
        context.message(chat::code('6') + trf(context, "{0} has been set to {1}!", {"Reach", chat::code('6') + text.str()}));
        return true;
    }

private:
    void swing(ModuleContext &context, double yaw, double pitch) {
        if ((moduleEnabled(context, "hit_box") && moduleSetting(context, "hit_box", "mode") == std::string("Blatant")) ||
            !acceptSwing()) {
            return;
        }
        const auto &player = context.world().player();
        const CombatVec origin = toCombatVec(player.position);
        const CombatVec direction = lookDirection(yaw, pitch);
        const auto hit = rayEntity(context, origin, direction, reachDistance(context),
                                   [&context](const Entity &entity) -> std::optional<CombatVec> {
                                       if (isNonCombatant(entity.identifier) || context.friends().contains(entity)) {
                                           return std::nullopt;
                                       }
                                       if (moduleEnabled(context, "hit_box") && hitBoxTargets(context, entity)) {
                                           return hitBoxSize(context, entity);
                                       }
                                       return CombatVec{kDefaultEntityWidth, kDefaultEntityHeight, kDefaultEntityWidth};
                                   });
        if (!hit || reachPathBlocked(context, origin, direction, hit->distance)) {
            return;
        }
        attackEntity(context, *hit->entity, clickOffset(*hit));
        hold(hit->entity->runtimeId);
    }

    bool misplacing(uint64_t runtimeId) const {
        return misplace_.value() && target_ != 0 && runtimeId == target_ && Clock::now() <= holdUntil_;
    }

    void hold(uint64_t runtimeId) {
        if (runtimeId != target_) shift_ = 0.0;
        target_ = runtimeId;
        holdUntil_ = Clock::now() + kMisplaceHold;
    }

    static void show(ModuleContext &context, const Entity &entity, const Vector3f &at) {
        if (entity.isPlayer()) {
            MovePlayerPacket move;
            move.mRuntimeActorId = static_cast<int64_t>(entity.runtimeId);
            move.mPosition = at;
            move.mRotation = {entity.pitch, entity.yaw, entity.headYaw};
            move.mOnGround = entity.onGround;
            context.sendToPlayer(move);
            return;
        }
        MoveActorAbsolutePacket move;
        move.mRuntimeActorId = static_cast<int64_t>(entity.runtimeId);
        move.mPosition = at;
        move.mRotation = {entity.pitch, entity.yaw, entity.headYaw};
        move.mOnGround = entity.onGround;
        context.sendToPlayer(move);
    }

    void release(ModuleContext &context) {
        if (target_ != 0) {
            if (const auto *entity = context.world().entity(target_)) show(context, *entity, entity->position);
        }
        target_ = 0;
        shift_ = 0.0;
    }

    bool acceptSwing() {
        const auto now = Clock::now();
        if (now - lastSwing_ < kSwingDebounce) {
            return false;
        }
        lastSwing_ = now;
        return true;
    }

    DecimalSetting &distance_;
    ToggleSetting &misplace_;
    Clock::time_point lastSwing_{};
    uint64_t target_ = 0;
    Clock::time_point holdUntil_{};
    double shift_ = 0.0;
};

SOLAR_MODULE(Reach);

}
}
