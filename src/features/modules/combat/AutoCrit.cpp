#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr float kJumpVelocity = 0.42f;
constexpr int64_t kMaximumWaitTicks = 8;
constexpr int64_t kMaximumHoldTicks = 20;
constexpr int64_t kStaleTicks = kMaximumHoldTicks + 2;
constexpr uint8_t kMinimumAirTicks = 3;

class AutoCrit final : public Module {
public:
    AutoCrit()
        : Module({"auto_crit", "AutoCrit", ModuleCategory::Combat, "Turns your hits into critical hits.", false,
                  {"acrit"}}),
          applyToFriends_(toggle("apply_to_friends", "Apply To Friends", false)) {
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            const auto *target = clientAttackTarget(context, packet);
            if (target == nullptr) {
                return;
            }
            registerClick(context, true);
            markCombatTarget(context, *target);
            if (bufferCritAttack(context, *target)) {
                event.cancel();
            }
        });
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (!mutate(context, packet)) {
                return;
            }
            if (complete(context, packet)) {
                event.cancel();
            } else {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        context.automation().critAttacks.clear();
    }

    void onTick(ModuleContext &context) override {
        auto &buffer = context.automation().critAttacks;
        const int64_t tick = context.world().player().tick;
        for (auto attack = buffer.begin(); attack != buffer.end();) {
            const bool stale = tick > attack->tick && tick - attack->tick > kStaleTicks;
            attack = stale ? buffer.erase(attack) : std::next(attack);
        }
        context.flushServer();
    }

private:
    static bool mutate(ModuleContext &context, PlayerAuthInputPacket &input) {
        auto &buffer = context.automation().critAttacks;
        if (buffer.empty()) {
            return false;
        }
        auto &first = buffer.front();
        const auto &player = context.world().player();
        const int64_t tick = player.tick;
        if (!player.onGround) {
            if (first.airTicks < 255) {
                ++first.airTicks;
            }
            if (first.jumped && first.airTicks == 1 && input.mDelta.y > 0.0f) {
                addInputFlag(input, PlayerAuthInputData::StartJumping);
                addInputFlag(input, PlayerAuthInputData::Jumping);
                addInputFlag(input, PlayerAuthInputData::JumpPressedRaw);
                addInputFlag(input, PlayerAuthInputData::JumpCurrentRaw);
            }
            if (first.jumped && first.airTicks < kMinimumAirTicks) {
                return false;
            }
            removeInputFlag(input, PlayerAuthInputData::Sprinting);
            removeInputFlag(input, PlayerAuthInputData::StartSprinting);
            addInputFlag(input, PlayerAuthInputData::StopSprinting);
            return true;
        }
        if (tick > first.tick && tick - first.tick >= kMaximumHoldTicks) {
            return true;
        }
        if (!first.jumped || (tick > first.jumpTick && tick - first.jumpTick >= kMaximumWaitTicks)) {
            setVelocity(context, {input.mDelta.x, kJumpVelocity, input.mDelta.z});
            first.jumped = true;
            first.jumpTick = tick;
        }
        return false;
    }

    static bool complete(ModuleContext &context, const PlayerAuthInputPacket &input) {
        auto &buffer = context.automation().critAttacks;
        if (buffer.empty()) {
            return false;
        }
        const auto attack = buffer.front();
        buffer.pop_front();
        const auto *target = context.world().entity(attack.target);
        if (target == nullptr || isDead(*target)) {
            return false;
        }
        context.sendToServer(input);
        sendAttack(context, *target);
        context.flushServer();
        return true;
    }

    ToggleSetting &applyToFriends_;
};

SOLAR_MODULE(AutoCrit);

}
}
