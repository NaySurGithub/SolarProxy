#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"

#include <cstdint>
#include <random>
#include <set>
#include <string>

namespace solar {
namespace {

constexpr uint8_t kHookTimeEvent = 13;
constexpr int64_t kCastTimeoutTicks = 40;
constexpr int64_t kBiteTimeoutTicks = 900;
constexpr int kMaximumDelayTicks = 10;
constexpr float kUnownedRadiusSquared = 144.0f;
const std::string kFishingRod = "minecraft:fishing_rod";
const std::string kFishingHook = "minecraft:fishing_hook";

enum class Phase {
    Idle,
    WaitingHook,
    WaitingBite,
    WaitingReel
};

class AutoFish final : public Module {
public:
    AutoFish() : Module({"auto_fish", "AutoFish", ModuleCategory::Player, "Fishes automatically.", false, {"afish"}}) {
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId != kHookTimeEvent) {
                return;
            }
            if (phase_ == Phase::WaitingBite && hookRuntimeId_ == packet.mRuntimeActorId) {
                phase_ = Phase::WaitingReel;
                deadlineTick_ = event.context().world().player().tick + randomDelay();
            }
        });
        onServerPacket<RemoveActorPacket>([this](RemoveActorPacket &packet, PacketEvent &event) {
            const bool tracked = (phase_ == Phase::WaitingBite || phase_ == Phase::WaitingReel) &&
                                 hookUniqueId_ != 0 && hookUniqueId_ == packet.mUniqueActorId;
            if (tracked) {
                reschedule(event.context());
            }
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType != InventoryTransactionType::ItemUse ||
                packet.mActionType != static_cast<int32_t>(BlockUseKind::ClickAir) ||
                itemIdentifier(packet.mItemInHand) != kFishingRod) {
                return;
            }
            clientTrigger_ = packet.mTriggerType;
            clientClick_ = packet.mClickPosition;
            manualUse(event.context());
        });
    }

    void onDisable(ModuleContext &context) override {
        reset(context, true);
    }

    void onTick(ModuleContext &context) override {
        if (context.automation().eating || itemIdentifier(context.inventory().heldItem()) != kFishingRod) {
            reset(context, true);
            return;
        }
        const int64_t tick = context.world().player().tick;
        switch (phase_) {
        case Phase::Idle: {
            if (tick < deadlineTick_) {
                return;
            }
            if (const auto *hook = scanHook(context, false)) {
                track(context, *hook);
                return;
            }
            const auto hooks = currentHooks(context);
            useItem(context);
            phase_ = Phase::WaitingHook;
            deadlineTick_ = tick + kCastTimeoutTicks;
            preCastHooks_ = hooks;
            break;
        }
        case Phase::WaitingHook:
            if (const auto *hook = scanHook(context, true)) {
                track(context, *hook);
                return;
            }
            if (tick >= deadlineTick_) {
                reschedule(context);
            }
            break;
        case Phase::WaitingBite:
        case Phase::WaitingReel:
            if (tick >= deadlineTick_) {
                useItem(context);
                reschedule(context);
            }
            break;
        }
    }

private:
    int64_t randomDelay() {
        std::uniform_int_distribution<int> delay(0, kMaximumDelayTicks);
        return delay(random_);
    }

    const Entity *scanHook(ModuleContext &context, bool allowUnowned) const {
        const auto &world = context.world();
        const auto &player = world.player();
        const Entity *unowned = nullptr;
        bool multipleUnowned = false;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (entity.identifier != kFishingHook) {
                continue;
            }
            if (entity.ownerUniqueId != 0 && entity.ownerUniqueId == player.uniqueId) {
                return &entity;
            }
            if (entity.ownerUniqueId != 0) {
                continue;
            }
            const float x = entity.position.x - player.position.x;
            const float y = entity.position.y - player.position.y;
            const float z = entity.position.z - player.position.z;
            if (preCastHooks_.count(runtimeId) != 0 || x * x + y * y + z * z > kUnownedRadiusSquared) {
                continue;
            }
            if (unowned != nullptr) {
                multipleUnowned = true;
            } else {
                unowned = &entity;
            }
        }
        if (!allowUnowned || multipleUnowned) {
            return nullptr;
        }
        return unowned;
    }

    static std::set<uint64_t> currentHooks(ModuleContext &context) {
        std::set<uint64_t> hooks;
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (entity.identifier == kFishingHook) {
                hooks.insert(runtimeId);
            }
        }
        return hooks;
    }

    void useItem(ModuleContext &context) const {
        auto &inventory = context.inventory();
        auto transaction = clickAirTransaction(inventory.selectedSlot(), inventory.heldItem(),
                                               context.world().player().position);
        transaction.mTriggerType = clientTrigger_;
        transaction.mClickPosition = clientClick_;
        context.sendToServer(transaction);
    }

    static void release(ModuleContext &context) {
        auto &inventory = context.inventory();
        context.sendToServer(
            releaseItemTransaction(inventory.selectedSlot(), inventory.heldItem(), context.world().player().position));
    }

    void reset(ModuleContext &context, bool releaseItem) {
        const bool active = phase_ != Phase::Idle;
        phase_ = Phase::Idle;
        hookRuntimeId_ = 0;
        hookUniqueId_ = 0;
        deadlineTick_ = 0;
        preCastHooks_.clear();
        if (releaseItem && active) {
            release(context);
        }
    }

    void reschedule(ModuleContext &context) {
        release(context);
        phase_ = Phase::Idle;
        hookRuntimeId_ = 0;
        hookUniqueId_ = 0;
        preCastHooks_.clear();
        deadlineTick_ = context.world().player().tick + randomDelay();
    }

    void track(ModuleContext &context, const Entity &hook) {
        phase_ = Phase::WaitingBite;
        hookRuntimeId_ = hook.runtimeId;
        hookUniqueId_ = hook.uniqueId;
        deadlineTick_ = context.world().player().tick + kBiteTimeoutTicks;
        preCastHooks_.clear();
    }

    void manualUse(ModuleContext &context) {
        if (phase_ != Phase::Idle) {
            reschedule(context);
            return;
        }
        if (scanHook(context, false) != nullptr) {
            reschedule(context);
            return;
        }
        const auto hooks = currentHooks(context);
        phase_ = Phase::WaitingHook;
        deadlineTick_ = context.world().player().tick + kCastTimeoutTicks;
        preCastHooks_ = hooks;
    }

    Phase phase_ = Phase::Idle;
    uint64_t hookRuntimeId_ = 0;
    int64_t hookUniqueId_ = 0;
    int64_t deadlineTick_ = 0;
    std::set<uint64_t> preCastHooks_;
    std::mt19937 random_{std::random_device{}()};
    ItemUseTriggerType clientTrigger_ = ItemUseTriggerType::Unknown;
    Vector3f clientClick_{0.0f, 0.0f, 0.0f};
};

SOLAR_MODULE(AutoFish);

}
}
