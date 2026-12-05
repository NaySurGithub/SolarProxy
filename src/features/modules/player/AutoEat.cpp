#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;

constexpr Milliseconds kActionCooldown{400};
constexpr Milliseconds kFoodCooldown{650};
constexpr Milliseconds kGappleCooldown{5000};
constexpr Milliseconds kMinimumHold{300};
constexpr Milliseconds kDefaultHold{1610};
constexpr Milliseconds kRetryBackoff{650};

Milliseconds holdDuration(const std::string &name) {
    Milliseconds duration = kDefaultHold;
    if (name == "minecraft:dried_kelp") {
        duration = kDefaultHold / 2;
    } else if (name == "minecraft:honey_bottle") {
        duration = kDefaultHold * 5 / 4;
    }
    return std::max(duration, kMinimumHold);
}

class AutoEat final : public Module {
public:
    AutoEat()
        : Module({"auto_eat", "AutoEat", ModuleCategory::Player, "Eats food when you get hungry or low on health.",
                  false, {"aeat"}}),
          hunger_(decimal("hunger", chat::code('6') + "Hunger", 17.0, 1.0, 20.0, 1.0)),
          gappleHearts_(decimal("gapple_hearts", chat::code('6') + "Gapple Hearts", 10.0, 0.0, 10.0, 0.5)),
          silentToggle_(toggle("silent", "Silent Eat", false)) {
        setForm(chat::gray() + "AutoEat automatically eats food when hunger is low.", false);
        hunger_.setHint("Eat normal food when hunger falls below this value", "Hunger");
        gappleHearts_.setHint("Eat golden apples at or below this health; " + chat::code('6') + "0" + chat::gray() +
                                  " disables it",
                              "Gapple Hearts");
    }

    void onDisable(ModuleContext &context) override {
        reset(context);
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (busy_) {
            if (now < releaseAt_) {
                return;
            }
            use(context, slot_);
            restore(context);
            nextAttemptAt_ = now + (cooldown_.count() > 0 ? cooldown_ : kRetryBackoff);
            cooldown_ = Milliseconds{0};
            return;
        }
        if (nextAttemptAt_ && now < *nextAttemptAt_) {
            return;
        }
        const auto &player = context.world().player();
        bool attempted = false;
        const double hearts = gappleHearts_.value();
        const bool wantsGapple = hearts > 0.0 && player.health <= hearts * 2.0;
        const bool wantsFood = player.hunger <= hunger_.value();
        for (const bool gapple : {true, false}) {
            if ((gapple && !wantsGapple) || (!gapple && !wantsFood)) {
                continue;
            }
            if (recentAction(now, gapple)) {
                attempted = true;
                continue;
            }
            if (start(context, gapple, now)) {
                return;
            }
            attempted = true;
        }
        if (attempted) {
            nextAttemptAt_ = now + kRetryBackoff;
        }
    }

private:
    bool recentAction(Clock::time_point now, bool gapple) const {
        if (lastGappleAt_ && now - *lastGappleAt_ < kActionCooldown) {
            return true;
        }
        if (gapple) {
            return false;
        }
        return lastFoodAt_ && now - *lastFoodAt_ < kActionCooldown;
    }

    static std::optional<int> find(const Inventory &inventory, bool gapple, int from, int to) {
        for (int slot = from; slot < to; ++slot) {
            const auto &item = inventory.item({ContainerKind::Inventory, slot});
            if (item.isAir()) {
                continue;
            }
            const auto name = itemIdentifier(item);
            if (gapple ? goldenAppleItem(name) : foodItem(name)) {
                return slot;
            }
        }
        return std::nullopt;
    }

    static std::optional<int> hotbarSlot(Inventory &inventory, bool gapple) {
        if (const auto slot = find(inventory, gapple, 0, Inventory::kHotbarSize)) {
            return slot;
        }
        const auto stored = find(inventory, gapple, Inventory::kHotbarSize, Inventory::kInventorySize);
        if (!stored) {
            return std::nullopt;
        }
        const auto empty = inventory.firstEmpty();
        if (!empty || empty->slot >= Inventory::kHotbarSize || !inventory.swapIntoHotbar(*stored, empty->slot)) {
            return std::nullopt;
        }
        return empty->slot;
    }

    void equip(ModuleContext &context, int slot) {
        context.inventory().equip(slot, !silent_);
    }

    static void use(ModuleContext &context, int slot) {
        context.sendToServer(clickAirTransaction(slot, context.inventory().item({ContainerKind::Inventory, slot}),
                                                 context.world().player().position));
        context.flushServer();
    }

    bool start(ModuleContext &context, bool gapple, Clock::time_point now) {
        auto &inventory = context.inventory();
        const auto slot = hotbarSlot(inventory, gapple);
        if (!slot) {
            return false;
        }
        originalSlot_ = inventory.selectedSlot();
        silent_ = silentToggle_.value();
        busy_ = true;
        context.automation().eating = true;
        equip(context, *slot);
        use(context, *slot);
        slot_ = *slot;
        cooldown_ = gapple ? kGappleCooldown : kFoodCooldown;
        if (gapple) {
            lastGappleAt_ = now;
        } else {
            lastFoodAt_ = now;
        }
        releaseAt_ = now + holdDuration(itemIdentifier(inventory.item({ContainerKind::Inventory, *slot})));
        return true;
    }

    void restore(ModuleContext &context) {
        if (!busy_) {
            return;
        }
        busy_ = false;
        context.automation().eating = false;
        equip(context, originalSlot_);
    }

    void reset(ModuleContext &context) {
        if (busy_) {
            use(context, slot_);
            if (originalSlot_ != slot_) {
                equip(context, originalSlot_);
            }
        }
        busy_ = false;
        context.automation().eating = false;
        silent_ = false;
        slot_ = 0;
        originalSlot_ = 0;
        cooldown_ = Milliseconds{0};
        nextAttemptAt_.reset();
        lastFoodAt_.reset();
        lastGappleAt_.reset();
    }

    DecimalSetting &hunger_;
    DecimalSetting &gappleHearts_;
    ToggleSetting &silentToggle_;
    bool busy_ = false;
    bool silent_ = false;
    int slot_ = 0;
    int originalSlot_ = 0;
    Milliseconds cooldown_{0};
    Clock::time_point releaseAt_;
    std::optional<Clock::time_point> nextAttemptAt_;
    std::optional<Clock::time_point> lastFoodAt_;
    std::optional<Clock::time_point> lastGappleAt_;
};

SOLAR_MODULE(AutoEat);

}
}
