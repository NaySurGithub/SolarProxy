#include "solar/game/world/BlockActions.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <cmath>
#include <limits>
#include <string>

namespace solar {
namespace {

constexpr float kDefaultMovement = 0.1f;
constexpr float kSprintFactor = 1.3f;
constexpr float kMinimumHunger = 6.0f;
constexpr float kForwardShare = 0.7f;
const std::string kMovementAttribute = "minecraft:movement";

class OmniSprint final : public Module {
public:
    OmniSprint()
        : Module({"omni_sprint", "OmniSprint", ModuleCategory::Movement, "Sprints in every direction, even backwards.",
                  false, {"omnisprint"}}) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            const auto has = [&packet](PlayerAuthInputData flag) { return packet.hasInputFlag(static_cast<int32_t>(flag)); };
            const float strafe = packet.mMotionX;
            const float forward = packet.mMotionY;
            const float length = std::sqrt(strafe * strafe + forward * forward);
            const bool sneaking = has(PlayerAuthInputData::Sneaking) || has(PlayerAuthInputData::SneakDown);
            const bool fed = context.world().player().hunger > kMinimumHunger;
            const bool boost = length > 0.1f && forward < kForwardShare * length && !sneaking && fed;
            if (boost) {
                addInputFlag(packet, PlayerAuthInputData::Sprinting);
                if (!boosting_) addInputFlag(packet, PlayerAuthInputData::StartSprinting);
                event.markModified();
            } else if (boosting_ && !has(PlayerAuthInputData::Sprinting)) {
                addInputFlag(packet, PlayerAuthInputData::StopSprinting);
                event.markModified();
            }
            if (boost != boosting_) {
                boosting_ = boost;
                sync(context);
            }
        });
        onServerPacket<UpdateAttributesPacket>([this](UpdateAttributesPacket &packet, PacketEvent &event) {
            if (!boosting_ || packet.mRuntimeActorId != static_cast<int64_t>(event.context().world().player().runtimeId)) {
                return;
            }
            for (auto &attribute : packet.mAttributes) {
                if (attribute.mName != kMovementAttribute) continue;
                attribute.mValue *= kSprintFactor;
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        if (!boosting_) return;
        boosting_ = false;
        sync(context);
    }

private:
    void sync(ModuleContext &context) const {
        const auto &player = context.world().player();
        const auto found = player.attributes.find(kMovementAttribute);
        const float base = found == player.attributes.end() ? kDefaultMovement : found->second;
        AttributeData attribute;
        attribute.mName = kMovementAttribute;
        attribute.mValue = boosting_ ? base * kSprintFactor : base;
        attribute.mMinimum = 0.0f;
        attribute.mMaximum = std::numeric_limits<float>::max();
        attribute.mDefaultMinimum = 0.0f;
        attribute.mDefaultMaximum = std::numeric_limits<float>::max();
        attribute.mDefaultValue = kDefaultMovement;
        UpdateAttributesPacket packet;
        packet.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
        packet.mAttributes.push_back(attribute);
        context.sendToPlayer(packet);
    }

    bool boosting_ = false;
};

SOLAR_MODULE(OmniSprint);

}
}
