#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/DeathInfoPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"

#include <chrono>
#include <cstdint>
#include <optional>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint8_t kDeathEvent = 3;
constexpr uint8_t kInstantDeathEvent = 61;
constexpr std::chrono::seconds kAttackWindow{10};
constexpr std::chrono::milliseconds kDebounce{1500};
const std::string kPlayerIdentifier = "minecraft:player";

class AutoGG final : public Module {
public:
    AutoGG() : Module({"auto_gg", "AutoGG", ModuleCategory::Player, "send gg after a kill or death"}) {
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId != kDeathEvent && packet.mEventId != kInstantDeathEvent) {
                return;
            }
            entityDeath(event.context(), packet.mRuntimeActorId);
        });
        onServerPacket<DeathInfoPacket>([this](DeathInfoPacket &, PacketEvent &event) {
            trigger(event.context());
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *target = clientAttackTarget(event.context(), packet)) {
                remember(target->runtimeId);
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        attacksSince(context, attackCursor_);
    }

    void onTick(ModuleContext &context) override {
        for (const auto &attack : attacksSince(context, attackCursor_)) {
            remember(attack.target);
        }
    }

private:
    void remember(uint64_t runtimeId) {
        lastAttacked_ = runtimeId;
        lastAttack_ = Clock::now();
    }

    void entityDeath(ModuleContext &context, uint64_t runtimeId) {
        if (runtimeId == context.world().player().runtimeId) {
            trigger(context);
            return;
        }
        const auto *entity = context.world().entity(runtimeId);
        if (entity == nullptr || entity->identifier != kPlayerIdentifier) {
            return;
        }
        if (lastAttacked_ == runtimeId && lastAttack_ && Clock::now() - *lastAttack_ <= kAttackWindow) {
            trigger(context);
        }
    }

    void trigger(ModuleContext &context) {
        const auto now = Clock::now();
        if (lastSent_ && now - *lastSent_ < kDebounce) {
            return;
        }
        lastSent_ = now;
        context.sendChat("gg");
    }

    uint64_t attackCursor_ = 0;
    uint64_t lastAttacked_ = 0;
    std::optional<Clock::time_point> lastAttack_;
    std::optional<Clock::time_point> lastSent_;
};

SOLAR_MODULE(AutoGG);

}
}
