#include "BdsSupport.h"

#include <chrono>

namespace solar {
namespace {
class BdsNoFall final : public bds_support::BdsSupport {
public:
    BdsNoFall() : BdsSupport({"bds_no_fall", "BdsNoFall", ModuleCategory::Movement,
                             chat::red() + "WORK FOR REALMS/FRIENDS WORLDS/BDS SERVERS", false, {"bdsnofall"}}) {
        onLateClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            movement(event.context(), packet);
        });
    }
    void onTick(ModuleContext &context) override {
        if (lastDimension_ != context.blocks().dimension()) { reset(); return; }
        if (active_ && Clock::now() >= expires_) { restore(context); active_ = false; }
    }

private:
    using Clock = std::chrono::steady_clock;
    void reset() override {
        BdsSupport::reset();
        previousY_.reset();
        fallen_ = 0.0;
        active_ = false;
        lastDimension_ = -1;
    }
    void movement(ModuleContext &context, const PlayerAuthInputPacket &input) {
        const auto &position = input.mPosition;
        const auto &player = context.world().player();
        if (lastDimension_ != context.blocks().dimension()) { reset(); lastDimension_ = context.blocks().dimension(); }
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
            !std::isfinite(input.mDelta.y) || std::abs(position.x) > 29999998.0f ||
            std::abs(position.z) > 29999998.0f || position.y < -64.0f || position.y > 4096.0f ||
            player.health <= 0.0f || player.gliding || input.mHasPredictedVehicle ||
            input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::HandleTeleport))) {
            restore(context); reset(); return;
        }
        const double descent = previousY_ ? *previousY_ - position.y : 0.0;
        previousY_ = position.y;
        if (player.onGround || input.mDelta.y > 0.001f || descent < -0.001) {
            restore(context); fallen_ = 0.0; active_ = false; return;
        }
        fallen_ += std::max(0.0, std::max(descent, -static_cast<double>(input.mDelta.y)));
        if (fallen_ >= 2.0) {
            restore(context);
            updatePlatform(context);
            lastDimension_ = context.blocks().dimension();
            previousY_ = position.y;
            fallen_ = 0.0;
            active_ = true;
            expires_ = Clock::now() + std::chrono::milliseconds(100);
        } else if (active_ && Clock::now() >= expires_) {
            restore(context); active_ = false;
        }
    }
    std::optional<double> previousY_;
    double fallen_ = 0.0;
    bool active_ = false;
    int lastDimension_ = -1;
    Clock::time_point expires_{};
};
SOLAR_MODULE(BdsNoFall);
}
}
