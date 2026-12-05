#include "solar/game/world/World.h"
#include "solar/interface/module/Automation.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

const std::string kIdentifier = "solar:jump_circle";
constexpr uint64_t kIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 40);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
constexpr auto kLifetime = std::chrono::milliseconds(1100);
constexpr float kGroundOffset = 0.015f;

EntityDataEntry floatEntry(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

class JumpCircles final : public Module {
public:
    JumpCircles()
        : Module({"jump_circles", "JumpCircles", ModuleCategory::Visual, "Draws a galaxy circle under you when you jump.",
                  false, {"jumpcircle"}}) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StartJumping)) &&
                event.context().automation().disablerJumpInput != &packet) {
                spawn(event.context());
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        for (const auto &circle : circles_) remove(context, circle.id);
        circles_.clear();
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        while (!circles_.empty() && now - circles_.front().spawned >= kLifetime) {
            remove(context, circles_.front().id);
            circles_.pop_front();
        }
    }

private:
    struct Circle {
        uint64_t id;
        Clock::time_point spawned;
    };

    void spawn(ModuleContext &context) {
        const auto &player = context.world().player();
        if (!player.initialized) return;
        const auto feet = player.feetPosition();
        AddActorPacket actor;
        const uint64_t id = kIdBase | ++serial_;
        actor.mUniqueActorId = static_cast<int64_t>(id);
        actor.mRuntimeActorId = static_cast<int64_t>(id);
        actor.mIdentifier = kIdentifier;
        actor.mPosition = {feet.x, feet.y + kGroundOffset, feet.z};
        EntityDataEntry flags;
        flags.mId = kEntityFlagsKey;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        actor.mMetadata.mEntries = {flags, floatEntry(kEntityWidthKey, 0.0f), floatEntry(kEntityHeightKey, 0.0f)};
        context.sendToPlayer(actor);
        circles_.push_back({id, Clock::now()});
    }

    static void remove(ModuleContext &context, uint64_t id) {
        RemoveActorPacket packet;
        packet.mUniqueActorId = static_cast<int64_t>(id);
        context.sendToPlayer(packet);
    }

    std::deque<Circle> circles_;
    uint64_t serial_ = 0;
};

SOLAR_MODULE(JumpCircles);

}
}
