#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int64_t kCheckIntervalTicks = 10;
constexpr float kThrowPitch = 90.0f;
constexpr std::chrono::seconds kAimTimeout{2};
constexpr std::chrono::seconds kRefillWindow{2};
const std::string kSplashPotion = "minecraft:splash_potion";
const std::string kLingeringPotion = "minecraft:lingering_potion";

bool healingSplashPotion(const ItemStack &item) {
    if (item.mCount <= 0 || (item.mDamage != 21 && item.mDamage != 22)) {
        return false;
    }
    const auto identifier = itemIdentifier(item);
    return identifier == kSplashPotion || identifier == kLingeringPotion;
}

class AutoPotion final : public Module {
public:
    AutoPotion()
        : Module({"auto_potion", "AutoPotion", ModuleCategory::Combat, "Throws a healing potion when you are low."}),
          hearts_(decimal("hearts", "Hearts", 6.0, 0.5, 9.5, 0.5)),
          switchDelay_(integer("switch_delay", "Switch Delay (ms)", 100, 0, 1000)),
          restoreDelay_(integer("restore_delay", "Restore Delay (ms)", 300, 0, 1000)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (aimOrThrow(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        if (pending_ && pending_->originalSlot != pending_->slot) {
            context.inventory().equip(pending_->originalSlot, true);
        }
        pending_.reset();
        lastTick_ = 0;
    }

    void onTick(ModuleContext &context) override {
        if (pending_) {
            execute(context);
            return;
        }
        const auto &player = context.world().player();
        if (player.tick - lastTick_ < kCheckIntervalTicks) {
            return;
        }
        const double hearts = hearts_.value();
        if (hearts <= 0.0 || player.health > hearts * 2.0) {
            return;
        }
        const auto slot = potionSlot(context);
        if (!slot) {
            return;
        }
        prepare(context, *slot);
        lastTick_ = player.tick;
    }

private:
    struct Throw {
        int slot = 0;
        int originalSlot = 0;
        ItemStack item;
        Clock::time_point throwAt;
        Clock::time_point abortAt;
        Clock::time_point restoreAt;
        Clock::time_point refillUntil;
        bool aimed = false;
        bool thrown = false;
        bool restored = false;
    };

    static std::optional<int> potionSlot(ModuleContext &context) {
        auto &inventory = context.inventory();
        if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, healingSplashPotion)) {
            return slot;
        }
        const auto stored = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, healingSplashPotion);
        if (!stored) {
            return std::nullopt;
        }
        const auto empty = inventory.emptyHotbarSlot();
        if (!empty) {
            return std::nullopt;
        }
        inventory.moveToHotbar(*stored, *empty);
        return empty;
    }

    void prepare(ModuleContext &context, int slot) {
        auto &inventory = context.inventory();
        const int original = inventory.selectedSlot();
        inventory.equip(slot, true);
        const auto now = Clock::now();
        const auto switchDelay = std::chrono::milliseconds(std::max(switchDelay_.value(), 0));
        Throw state;
        state.slot = slot;
        state.originalSlot = original;
        state.item = inventory.item({ContainerKind::Inventory, slot});
        state.throwAt = now + switchDelay;
        state.abortAt = now + switchDelay + kAimTimeout;
        pending_ = state;
    }

    bool aimOrThrow(ModuleContext &context, PlayerAuthInputPacket &input) {
        if (!pending_ || pending_->thrown) {
            return false;
        }
        const auto now = Clock::now();
        if (pending_->aimed) {
            pending_->thrown = true;
            pending_->restoreAt = now + std::chrono::milliseconds(std::max(restoreDelay_.value(), 0));
            pending_->refillUntil = pending_->restoreAt + kRefillWindow;
            throwPotion(context, *pending_);
            return false;
        }
        if (now < pending_->throwAt) {
            return false;
        }
        pending_->aimed = true;
        input.mRotation.x = kThrowPitch;
        input.mInteractRotationX = kThrowPitch;
        return true;
    }

    static void throwPotion(ModuleContext &context, const Throw &state) {
        auto transaction = clickAirTransaction(state.slot, state.item, context.world().player().position);
        transaction.mBlockFace = -1;
        transaction.mTriggerType = ItemUseTriggerType::PlayerInput;
        transaction.mClientInteractPrediction = ItemUsePredictedResult::Success;
        context.sendToServer(transaction);
        context.flushServer();
    }

    void execute(ModuleContext &context) {
        auto &inventory = context.inventory();
        const auto now = Clock::now();
        if (!pending_->thrown) {
            if (now < pending_->abortAt) {
                return;
            }
            if (pending_->originalSlot != pending_->slot) {
                inventory.equip(pending_->originalSlot, true);
            }
            pending_.reset();
            return;
        }
        if (!pending_->restored) {
            if (now < pending_->restoreAt) {
                return;
            }
            pending_->restored = true;
            if (pending_->originalSlot != pending_->slot) {
                inventory.equip(pending_->originalSlot, true);
            }
        }
        if (refill(context, pending_->slot) || Clock::now() > pending_->refillUntil) {
            pending_.reset();
        }
    }

    static bool refill(ModuleContext &context, int slot) {
        auto &inventory = context.inventory();
        const auto &target = inventory.item({ContainerKind::Inventory, slot});
        if (target.mCount != 0 && !target.isAir()) {
            return false;
        }
        const auto from = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, healingSplashPotion);
        if (!from) {
            return true;
        }
        inventory.moveToHotbar(*from, slot);
        return true;
    }

    DecimalSetting &hearts_;
    IntegerSetting &switchDelay_;
    IntegerSetting &restoreDelay_;
    std::optional<Throw> pending_;
    int64_t lastTick_ = 0;
};

SOLAR_MODULE(AutoPotion);

}
}
