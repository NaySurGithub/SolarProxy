#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kRefillWindow = std::chrono::seconds(2);

bool standardSoup(const ItemStack &item) {
    if (item.mCount <= 0) {
        return false;
    }
    const auto identifier = itemIdentifier(item);
    return identifier == "minecraft:mushroom_stew" || identifier == "minecraft:rabbit_stew" ||
           identifier == "minecraft:beetroot_soup" || identifier == "minecraft:suspicious_stew";
}

bool bowl(const ItemStack &item) {
    return item.mCount > 0 && itemIdentifier(item) == "minecraft:bowl";
}

class AutoSoup final : public Module {
public:
    AutoSoup()
        : Module({"auto_soup",
                  "AutoSoup",
                  ModuleCategory::Combat,
                  "Eats soup when you are low (soup PvP).",
                  false,
                  {"soup"}}),
          hearts_(decimal("hearts", "Hearts", 6.0, 0.5, 9.5, 0.5)),
          soupItem_(text("soup_item", "Soup Item", "Automatic", 256)),
          switchDelay_(integer("switch_delay", "Switch Delay (ms)", 50, 0, 1000)),
          soupDelay_(integer("soup_delay", "Soup Delay (ms)", 150, 0, 2000)),
          dropBowls_(toggle("drop_bowls", "Drop Bowls", true)), refill_(toggle("refill", "Refill Hotbar", true)) {
        soupItem_.useInventoryItems();
        soupItem_.setHint("Choose an item from your inventory. Automatic uses standard stews.");
    }

    void onDisable(ModuleContext &context) override {
        if (pending_ && !pending_->restored && pending_->originalSlot != pending_->slot) {
            context.inventory().equip(pending_->originalSlot, true);
        }
        pending_.reset();
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (pending_) {
            step(context, now);
            return;
        }
        const auto &player = context.world().player();
        if (!player.initialized || player.health <= 0.0f || player.health > hearts_.value() * 2.0 || now < nextSoup_) {
            return;
        }
        const auto slot = soupSlot(context);
        if (!slot) {
            return;
        }
        auto &inventory = context.inventory();
        Use use;
        use.slot = *slot;
        use.originalSlot = inventory.selectedSlot();
        inventory.equip(use.slot, true);
        use.useAt = now + std::chrono::milliseconds(std::max(switchDelay_.value(), 0));
        pending_ = use;
    }

private:
    struct Use {
        int slot = 0;
        int originalSlot = 0;
        Clock::time_point useAt;
        Clock::time_point refillUntil;
        bool used = false;
        bool restored = false;
    };

    bool soup(const ItemStack &item) const {
        if (item.isAir() || item.mCount <= 0) {
            return false;
        }
        return soupItem_.value() == "Automatic" ? standardSoup(item) : itemIdentifier(item) == soupItem_.value();
    }

    std::optional<int> soupSlot(ModuleContext &context) const {
        auto &inventory = context.inventory();
        const auto matches = [this](const ItemStack &item) {
            return soup(item);
        };
        if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, matches)) {
            return slot;
        }
        if (!refill_.value()) {
            return std::nullopt;
        }
        const auto stored = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, matches);
        const auto empty = inventory.emptyHotbarSlot();
        if (!stored || !empty) {
            return std::nullopt;
        }
        return inventory.moveToHotbar(*stored, *empty) ? empty : std::nullopt;
    }

    void step(ModuleContext &context, Clock::time_point now) {
        auto &inventory = context.inventory();
        if (!pending_->used) {
            if (now < pending_->useAt) {
                return;
            }
            const auto &item = inventory.item({ContainerKind::Inventory, pending_->slot});
            if (!soup(item)) {
                finish(context);
                return;
            }
            auto transaction = clickAirTransaction(pending_->slot, item, context.world().player().position);
            transaction.mBlockFace = -1;
            transaction.mTriggerType = ItemUseTriggerType::PlayerInput;
            transaction.mClientInteractPrediction = ItemUsePredictedResult::Success;
            context.sendToServer(transaction);
            context.flushServer();
            pending_->used = true;
            pending_->refillUntil = now + kRefillWindow;
            nextSoup_ = now + std::chrono::milliseconds(std::max(soupDelay_.value(), 0));
            return;
        }
        const SlotRef slot{ContainerKind::Inventory, pending_->slot};
        if (dropBowls_.value() && bowl(inventory.item(slot))) {
            inventory.drop(slot);
        }
        if (!pending_->restored) {
            pending_->restored = true;
            if (pending_->originalSlot != pending_->slot) {
                inventory.equip(pending_->originalSlot, true);
            }
        }
        const auto &left = inventory.item(slot);
        const bool settled = left.mCount == 0 || left.isAir() || (bowl(left) && !dropBowls_.value());
        if (!settled) {
            if (now > pending_->refillUntil) {
                pending_.reset();
            }
            return;
        }
        const bool empty = left.mCount == 0 || left.isAir();
        if (refill_.value() && empty) {
            if (const auto from = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize,
                                                     [this](const ItemStack &item) {
                                                         return soup(item);
                                                     })) {
                inventory.moveToHotbar(*from, pending_->slot);
            }
        }
        pending_.reset();
    }

    void finish(ModuleContext &context) {
        if (pending_->originalSlot != pending_->slot) {
            context.inventory().equip(pending_->originalSlot, true);
        }
        pending_.reset();
    }

    DecimalSetting &hearts_;
    TextSetting &soupItem_;
    IntegerSetting &switchDelay_;
    IntegerSetting &soupDelay_;
    ToggleSetting &dropBowls_;
    ToggleSetting &refill_;
    std::optional<Use> pending_;
    Clock::time_point nextSoup_{};
};

SOLAR_MODULE(AutoSoup);

}
}
