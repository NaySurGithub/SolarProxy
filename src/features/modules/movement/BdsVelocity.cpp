#include "BdsSupport.h"

#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <chrono>

namespace solar {
namespace {
class BdsVelocity final : public bds_support::BdsSupport {
public:
    BdsVelocity() : BdsSupport({"bds_velocity", "BdsVelocity", ModuleCategory::Movement,
                               chat::red() + "WORK FOR REALMS/FRIENDS WORLDS/BDS SERVERS", false, {"bdsvelocity"}}) {
        onServerPacket<SetActorMotionPacket>([this](SetActorMotionPacket &packet, PacketEvent &event) {
            wall(event.context(), packet);
        });
        onServerPacket<MovePlayerPacket>([this](MovePlayerPacket &packet, PacketEvent &event) {
            if (static_cast<uint64_t>(packet.mRuntimeActorId) == event.context().world().player().runtimeId &&
                packet.mMode != MovePlayerMode::Normal && packet.mMode != MovePlayerMode::HeadRotation) {
                restore(event.context());
                reset();
            }
        });
    }
    void onEnable(ModuleContext &) override { reset(); }
    void onTick(ModuleContext &context) override {
        if (dimension_ != context.blocks().dimension()) { reset(); return; }
        if (context.world().player().health <= 0.0f || Clock::now() >= expires_) restore(context);
    }

private:
    using Clock = std::chrono::steady_clock;
    void wall(ModuleContext &context, const SetActorMotionPacket &motion) {
        const auto &player = context.world().player();
        if (motion.mRuntimeActorId != player.runtimeId || player.runtimeId == 0) return;
        const auto &position = player.position;
        const auto &velocity = motion.mMotion;
        if (player.health <= 0.0f || !std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z) || !std::isfinite(velocity.x) || !std::isfinite(velocity.y) ||
            !std::isfinite(velocity.z) || std::abs(position.x) > 29999996.0f ||
            std::abs(position.z) > 29999996.0f || position.y < -64.0f || position.y > 4096.0f) {
            restore(context); reset(); return;
        }
        if (std::hypot(velocity.x, velocity.z) < 0.0001f) return;
        if (dimension_ != context.blocks().dimension()) reset();
        dimension_ = context.blocks().dimension();
        restore(context);
        if (!support_) context.blocks().palette().forEachState([this](uint32_t id, const BlockState &state) {
            if (!support_ && state.name == "minecraft:invisible_bedrock") support_ = id;
        });
        if (!support_) return;
        const bool alongX = std::abs(velocity.x) >= std::abs(velocity.z);
        const double axis = alongX ? position.x : position.z;
        const float push = alongX ? velocity.x : velocity.z;
        const int plane = push > 0 ? static_cast<int>(std::ceil(axis + 0.3))
                                   : static_cast<int>(std::floor(axis - 0.3)) - 1;
        const int center = static_cast<int>(std::floor(alongX ? position.z : position.x));
        const int feetY = static_cast<int>(std::floor(static_cast<double>(position.y) - kPlayerEyeHeight + 0.01));
        const auto range = context.blocks().heightRange(dimension_);
        for (int height = 0; height < 3; ++height) {
            const int y = feetY + height;
            if (y < range.minimumY() || y > range.maximumY()) continue;
            for (int width = -1; width <= 1; ++width) {
                const BlockPos key{alongX ? plane : center + width, y, alongX ? center + width : plane};
                const auto block = context.blocks().blockAt(key.x, key.y, key.z);
                if (block.found() && block.state->name == "minecraft:air") {
                    send(context, key, *support_);
                    placed_.insert(key);
                }
            }
        }
        expires_ = Clock::now() + std::chrono::milliseconds(200);
    }
    Clock::time_point expires_{};
};
SOLAR_MODULE(BdsVelocity);
}
}
