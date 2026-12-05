#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

namespace solar {
namespace {

constexpr double kMinimumDistance = 2.8;
constexpr float kMaximumDownward = -0.001f;
constexpr float kLift = 0.1f;

class NoFall final : public Module {
public:
    NoFall() : Module({"no_fall", "NoFall", ModuleCategory::Player, "Cancels fall damage."}) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &) override {
        active_ = false;
        groundY_ = 0.0f;
    }

private:
    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        const auto &player = context.world().player();
        if (player.onGround || player.fallDistance < kMinimumDistance || input.mDelta.y >= kMaximumDownward) {
            active_ = false;
            return false;
        }
        const bool wasActive = active_;
        active_ = !wasActive;
        if (!wasActive) {
            groundY_ = input.mPosition.y;
            return false;
        }
        const auto lookup = context.blocks().blockAt(static_cast<int>(input.mPosition.x),
                                                     static_cast<int>(groundY_) + 1,
                                                     static_cast<int>(input.mPosition.z));
        if (!lookup.found() || lookup.state->name != "minecraft:air") {
            return false;
        }
        input.mPosition.y = groundY_ + kLift;
        input.mDelta = {0.0f, 0.0f, 0.0f};
        return true;
    }

    bool active_ = false;
    float groundY_ = 0.0f;
};

SOLAR_MODULE(NoFall);

}
}
