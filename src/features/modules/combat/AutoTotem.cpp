#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint8_t kTotemEvent = 65;
constexpr std::chrono::milliseconds kNormalCooldown{100};
constexpr int kInventoryWindow = 0;
const std::string kTotem = "minecraft:totem_of_undying";
const std::string kNormal = "Normal";
const std::string kZeqa = "Zeqa";
const std::string kHand = "Hand";
const SlotRef kOffhand{ContainerKind::Offhand, 0};

bool isTotem(const ItemStack &item) {
    return itemIdentifier(item) == kTotem;
}

InventoryActionData containerAction(int slot, const ItemStack &from, const ItemStack &to) {
    InventoryActionData action;
    action.mSource.mType = InventorySourceType::Container;
    action.mSource.mContainerId = kInventoryWindow;
    action.mSlot = slot;
    action.mFromItem = from;
    action.mToItem = to;
    return action;
}

class AutoTotem final : public Module {
public:
    AutoTotem()
        : Module({"auto_totem", "AutoTotem", ModuleCategory::Combat, "Automatically equips totems of undying.", false,
                  {"atotem"}}),
          showCounter_(toggle("show_counter",
                              chat::code('6') + "Show Counter " + chat::gray() + "(shows amount of totems left)", false)),
          delay_(integer("delay", chat::code('6') + "Delay " + chat::gray() + "(ticks to wait before equipping totem)",
                         0, 0, 5)),
          hearts_(decimal("hearts",
                          chat::code('6') + "Hearts " + chat::gray() +
                              "(Equip a totem when your health falls below this)",
                          6.0, 0.5, 10.0, 0.5)),
          mode_(choice("mode", chat::code('6') + "Mode", {kNormal, kZeqa, kHand}, kNormal)) {
        setUsages({"status"});
        setForm(chat::code('6') + "AutoTotem will automatically equip totems of undying.\n" + chat::gray() +
                    "Shortcuts: /at",
                false);
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (packet.mRuntimeActorId != context.world().player().runtimeId || packet.mEventId != kTotemEvent) {
                return;
            }
            popped(context);
        });
    }

    void onDisable(ModuleContext &context) override {
        restoreHand(context);
    }

    void onSettingsChanged(ModuleContext &context) override {
        if (mode_.value() != lastMode_) {
            restoreHand(context);
            lastMode_ = mode_.value();
        }
    }

    void onEnable(ModuleContext &) override {
        lastMode_ = mode_.value();
    }

    void onTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (player.health > hearts_.value() * 2.0 && combatTarget(context) == nullptr) {
            restoreHand(context);
            return;
        }
        tryEquip(context, false);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.front() != "status") {
            return false;
        }
        context.message(diagnostics(context));
        return true;
    }

private:
    void popped(ModuleContext &context) {
        auto &inventory = context.inventory();
        if (showCounter_.value()) {
            SetTitlePacket title;
            title.mType = SetTitlePacket::Type::Actionbar;
            title.mText = chat::code('6') + trf(context, "Totems left: {0}", {chat::code('f') + std::to_string(inventory.count(kTotem))});
            title.mFadeInTime = 0;
            title.mStayTime = 0;
            title.mFadeOutTime = 0;
            context.sendToPlayer(title);
        }
        if (mode_.value() != kHand) {
            inventory.assume(kOffhand, ItemStack::air());
        }
        tryEquip(context, true);
    }

    void tryEquip(ModuleContext &context, bool force) {
        const int64_t tick = context.world().player().tick;
        if (context.inventory().pending() || (!force && tick - lastEquipTick_ <= delay_.value())) {
            return;
        }
        equip(context, tick);
    }

    void equip(ModuleContext &context, int64_t tick) {
        if (mode_.value() == kHand) {
            equipHand(context, tick);
            return;
        }
        auto &inventory = context.inventory();
        if (isTotem(inventory.item(kOffhand))) {
            return;
        }
        auto slot = inventory.findSlot(0, Inventory::kHotbarSize, isTotem);
        if (!slot) {
            slot = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, isTotem);
        }
        if (!slot) {
            return;
        }
        if (mode_.value() == kZeqa) {
            equipZeqa(context, *slot);
            return;
        }
        const auto now = Clock::now();
        if (lastSwap_ != Clock::time_point{} && now - lastSwap_ < kNormalCooldown) {
            return;
        }
        const SlotRef source{ContainerKind::Inventory, *slot};
        lastSwap_ = now;
        if (inventory.item(source).mNetId == 0) {
            inventory.legacyExchange(source, kOffhand);
        } else if (!inventory.exchange(source, kOffhand, SlotNaming::Split)) {
            return;
        }
        lastEquipTick_ = tick;
    }

    void equipHand(ModuleContext &context, int64_t tick) {
        auto &inventory = context.inventory();
        const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, isTotem);
        if (!slot) {
            return;
        }
        const int selected = inventory.selectedSlot();
        if (!handActive_) {
            handPrevious_ = selected;
            handActive_ = true;
        }
        if (selected != *slot) {
            inventory.equip(*slot, true);
        }
        lastEquipTick_ = tick;
    }

    void restoreHand(ModuleContext &context) {
        if (!handActive_) {
            return;
        }
        handActive_ = false;
        auto &inventory = context.inventory();
        if (handPrevious_ >= 0 && handPrevious_ < Inventory::kHotbarSize && inventory.selectedSlot() != handPrevious_) {
            inventory.equip(handPrevious_, true);
        }
    }

    void equipZeqa(ModuleContext &context, int source) {
        auto &inventory = context.inventory();
        const int original = inventory.selectedSlot();
        const int hotbar = source < Inventory::kHotbarSize ? source : (original + 1) % Inventory::kHotbarSize;
        const SlotRef from{ContainerKind::Inventory, source};
        const SlotRef to{ContainerKind::Inventory, hotbar};
        if (source == hotbar) {
            dropZeqa(context, source, hotbar, original, ItemStack::air(), false);
            return;
        }
        const auto displaced = inventory.item(to);
        const bool swapped = inventory.item(from).mNetId == 0 ? inventory.legacyExchange(from, to)
                                                               : inventory.exchange(from, to, SlotNaming::Split);
        if (swapped) {
            dropZeqa(context, source, hotbar, original, displaced, true);
        }
    }

    void dropZeqa(ModuleContext &context, int source, int hotbar, int original, const ItemStack &displaced,
                  bool restoreDisplaced) {
        auto &inventory = context.inventory();
        const auto instance = inventory.item({ContainerKind::Inventory, hotbar});
        inventory.equip(hotbar, true);
        auto dropped = instance;
        dropped.mCount = 1;
        auto remaining = instance;
        remaining.mCount -= 1;
        if (remaining.mCount <= 0) {
            remaining = ItemStack::air();
        }
        InventoryTransactionPacket transaction;
        transaction.mTransactionType = InventoryTransactionType::Normal;
        InventoryActionData world;
        world.mSource.mType = InventorySourceType::WorldInteraction;
        world.mSource.mFlag = InventorySourceFlag::DropItem;
        world.mSlot = 0;
        world.mFromItem = ItemStack::air();
        world.mToItem = dropped;
        transaction.mActions.push_back(world);
        transaction.mActions.push_back(containerAction(hotbar, instance, restoreDisplaced ? displaced : remaining));
        if (restoreDisplaced) {
            transaction.mActions.push_back(containerAction(source, displaced, remaining));
        }
        context.sendToServer(transaction);
        if (restoreDisplaced) {
            inventory.assume({ContainerKind::Inventory, hotbar}, displaced);
            inventory.assume({ContainerKind::Inventory, source}, remaining);
        } else {
            inventory.assume({ContainerKind::Inventory, hotbar}, remaining);
        }
        inventory.equip(original, true);
        lastEquipTick_ = context.world().player().tick;
    }

    std::string diagnostics(ModuleContext &context) const {
        auto &inventory = context.inventory();
        const auto &offhand = inventory.item(kOffhand);
        auto slot = inventory.findSlot(0, Inventory::kHotbarSize, isTotem);
        if (!slot) {
            slot = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, isTotem);
        }
        std::string totem = "none found";
        if (slot) {
            const auto &item = inventory.item({ContainerKind::Inventory, *slot});
            totem = "slot " + std::to_string(*slot) + " (count " + std::to_string(item.mCount) + ", stack_id " +
                    std::to_string(item.mNetId) + ")";
        }
        const auto value = [](const std::string &label, const std::string &text) {
            return chat::gray() + label + "=" + chat::code('f') + text;
        };
        const auto &player = context.world().player();
        return chat::code('6') + "AutoTotem " + value("mode", mode_.value()) + "\n" +
               value("health", chat::decimal(player.health)) + " " + value("threshold", chat::decimal(hearts_.value() * 2.0)) +
               " " + value("fighting", combatTarget(context) != nullptr ? "true" : "false") + "\n" +
               value("offhand", offhand.isAir() || offhand.mCount == 0 ? "empty" : itemIdentifier(offhand)) + "\n" +
               value("totem", totem) + "\n" + value("pending", inventory.pending() ? "true" : "false") + " " +
               value("last equip tick", std::to_string(lastEquipTick_)) + " " +
               value("tick", std::to_string(player.tick)) + "\n" +
               value("hand mode active", handActive_ ? "true" : "false") + " " +
               value("previous slot", std::to_string(handPrevious_));
    }

    ToggleSetting &showCounter_;
    IntegerSetting &delay_;
    DecimalSetting &hearts_;
    ChoiceSetting &mode_;
    std::string lastMode_;
    int64_t lastEquipTick_ = 0;
    Clock::time_point lastSwap_{};
    bool handActive_ = false;
    int handPrevious_ = 0;
};

SOLAR_MODULE(AutoTotem);

}
}
