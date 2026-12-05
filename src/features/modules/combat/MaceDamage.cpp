#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kWalkStep = 14.99;
constexpr double kTolerance = 0.005;
constexpr double kLandingHeight = 0.2;
constexpr std::chrono::milliseconds kStepDelay{25};
constexpr double kPi = 3.14159265358979323846;

Vector3f cameraDirection(float yaw, float pitch) {
    const double yawRadians = yaw * kPi / 180.0;
    const double pitchRadians = pitch * kPi / 180.0;
    const double cosPitch = std::cos(pitchRadians);
    return {static_cast<float>(-std::sin(yawRadians) * cosPitch), static_cast<float>(-std::sin(pitchRadians)),
            static_cast<float>(std::cos(yawRadians) * cosPitch)};
}

class MaceDamage final : public Module {
public:
    MaceDamage()
        : Module({"mace_damage", "MaceDamage", ModuleCategory::Combat, "power up mace attacks", false, {"macedmg"}}) {
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            const auto *target = clientAttackTarget(event.context(), packet);
            if (target != nullptr && maceDamageAttack(event.context(), *target)) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        locked_ = moduleEnabled(context, "mace_swap");
        if (locked_) {
            context.message(chat::red() + trf(context, "Disable {0} first.", {"MaceSwap"}));
        }
    }

    void onDisable(ModuleContext &context) override {
        context.automation().maceDamage = {};
    }

    void onTick(ModuleContext &context) override {
        if (!locked_) {
            return;
        }
        locked_ = false;
        if (auto *host = context.moduleHost()) {
            host->setEnabled(*this, false);
        }
    }

    void onClickTick(ModuleContext &context) override {
        auto &run = context.automation().maceDamage;
        if (!run.active || Clock::now() < run.nextStep) {
            return;
        }
        const std::array<double, 3> goal{run.origin[0], run.origin[1] + (run.phase == 0 ? run.rise : kLandingHeight),
                                         run.origin[2]};
        if (step(context, run, goal)) {
            return;
        }
        if (run.phase == 0) {
            run.phase = 1;
            run.nextStep = Clock::now();
            return;
        }
        const auto target = run.target;
        run = {};
        const auto *entity = context.world().entity(target);
        if (entity == nullptr || isDead(*entity)) {
            return;
        }
        registerClick(context, true);
        markCombatTarget(context, *entity);
        if (!bufferCritAttack(context, *entity)) {
            sendAttack(context, *entity);
        }
    }

private:
    static bool step(ModuleContext &context, MaceDamageRun &run, const std::array<double, 3> &goal) {
        const double dx = goal[0] - run.current[0];
        const double dy = goal[1] - run.current[1];
        const double dz = goal[2] - run.current[2];
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance <= kTolerance) {
            return false;
        }
        const double scale = std::min(distance, kWalkStep) / distance;
        const std::array<double, 3> next{run.current[0] + dx * scale, run.current[1] + dy * scale,
                                         run.current[2] + dz * scale};
        const auto &player = context.world().player();
        int64_t tick = player.tick;
        if (tick <= run.lastTick) {
            tick = run.lastTick + 1;
        }
        PlayerAuthInputPacket input;
        input.mRotation = {player.pitch, player.yaw, player.headYaw};
        input.mPosition = {static_cast<float>(next[0]), static_cast<float>(next[1]), static_cast<float>(next[2])};
        input.mDelta = {static_cast<float>(next[0] - run.current[0]), static_cast<float>(next[1] - run.current[1]),
                        static_cast<float>(next[2] - run.current[2])};
        input.mInputMode = PlayerInputMode::Touch;
        input.mPlayMode = PlayerClientPlayMode::Normal;
        input.mInputInteractionModel = PlayerInputInteractionModel::Touch;
        input.mInteractRotationX = player.pitch;
        input.mInteractRotationY = player.yaw;
        input.mTick = tick;
        input.mCameraOrientation = cameraDirection(player.yaw, player.pitch);
        context.sendToServer(input);
        context.flushServer();
        run.current = next;
        run.lastTick = tick;
        run.nextStep = Clock::now() + kStepDelay;
        return true;
    }

    bool locked_ = false;
};

SOLAR_MODULE(MaceDamage);

}
}
