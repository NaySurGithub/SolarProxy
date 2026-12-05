#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
using ArmorValues = std::array<double, 4>;

constexpr std::chrono::milliseconds kInterval{50};
constexpr int kProtection = 0;
constexpr int kFireProtection = 1;
constexpr int kFeatherFalling = 2;
constexpr int kBlastProtection = 3;
constexpr int kProjectileProtection = 4;
constexpr int kThorns = 5;
constexpr int kBindingCurse = 27;
constexpr int kChestSlot = 1;
constexpr int kBootsSlot = 3;
const std::string kTurtleHelmet = "minecraft:turtle_helmet";

bool endsWith(const std::string &text, const std::string &suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool contains(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
}

std::optional<int> armorSlot(const std::string &name) {
    if (endsWith(name, "_helmet") || name == kTurtleHelmet) {
        return 0;
    }
    if (endsWith(name, "_chestplate")) {
        return 1;
    }
    if (endsWith(name, "_leggings")) {
        return 2;
    }
    if (endsWith(name, "_boots")) {
        return 3;
    }
    return std::nullopt;
}

double baseScore(const std::string &name, int slot) {
    if (name.empty()) {
        return 0.0;
    }
    ArmorValues protection = {1.0, 3.0, 2.0, 1.0};
    double toughness = 0.0;
    if (contains(name, "netherite_")) {
        protection = {3.0, 8.0, 6.0, 3.0};
        toughness = 3.0;
    } else if (contains(name, "diamond_")) {
        protection = {3.0, 8.0, 6.0, 3.0};
        toughness = 2.0;
    } else if (contains(name, "iron_")) {
        protection = {2.0, 6.0, 5.0, 2.0};
    } else if (contains(name, "chainmail_") || contains(name, "copper_")) {
        protection = {2.0, 5.0, 4.0, 1.0};
    } else if (contains(name, "golden_") || contains(name, "gold_")) {
        protection = {2.0, 5.0, 3.0, 1.0};
    } else if (name == kTurtleHelmet) {
        protection = {2.0, 0.0, 0.0, 0.0};
    } else if (contains(name, "leather_")) {
        protection = {1.0, 3.0, 2.0, 1.0};
    }
    return protection[slot] * 5.0 + toughness;
}

int maximumDurability(const std::string &name) {
    static const std::map<std::string, std::array<int, 4>> kDurability = {
        {"leather", {55, 80, 75, 65}},       {"golden", {77, 112, 105, 91}},
        {"chainmail", {165, 240, 225, 195}}, {"iron", {165, 240, 225, 195}},
        {"copper", {121, 176, 165, 143}},    {"diamond", {363, 528, 495, 429}},
        {"netherite", {407, 592, 555, 481}}};
    const auto slot = armorSlot(name);
    if (!slot) {
        return 0;
    }
    std::string item = name.rfind("minecraft:", 0) == 0 ? name.substr(10) : name;
    if (item == "turtle_helmet") {
        return 275;
    }
    const auto found = kDurability.find(item.substr(0, item.find('_')));
    return found == kDurability.end() ? 0 : found->second[*slot];
}

int damageOf(const ItemStack &item) {
    if (item.mTag.isCompound()) {
        if (const auto *damage = item.mTag.get("Damage")) {
            switch (damage->getType()) {
            case Tag::Type::Byte:
                return damage->asByte();
            case Tag::Type::Short:
                return damage->asShort();
            case Tag::Type::Int:
                return damage->asInt();
            case Tag::Type::Long:
                return static_cast<int>(damage->asLong());
            default:
                break;
            }
        }
    }
    return item.mDamage;
}

double durabilityMultiplier(const std::string &name, const ItemStack &item) {
    const int maximum = maximumDurability(name);
    if (maximum <= 0) {
        return 1.0;
    }
    const double remaining = std::clamp(static_cast<double>(maximum - damageOf(item)) / maximum, 0.0, 1.0);
    return 0.8 + remaining * 0.2;
}

double score(const std::string &name, int slot, const ItemStack &item) {
    double total = baseScore(name, slot);
    total += enchantmentLevel(item, kProtection) * 3.0;
    total += enchantmentLevel(item, kFireProtection) * 1.5;
    if (slot == kBootsSlot) {
        total += enchantmentLevel(item, kFeatherFalling);
    }
    total += enchantmentLevel(item, kBlastProtection) * 2.0;
    total += enchantmentLevel(item, kProjectileProtection) * 2.0;
    total -= enchantmentLevel(item, kThorns) * 0.5;
    return total * durabilityMultiplier(name, item);
}

std::string nameOf(const ItemStack &item) {
    return item.isAir() || item.mCount == 0 ? std::string() : itemIdentifier(item);
}

class AutoEquip final : public Module {
public:
    AutoEquip()
        : Module({"auto_equip", "AutoEquip", ModuleCategory::Player, "Equips the best available armour."}) {
    }

    void onEnable(ModuleContext &) override {
        next_ = {};
    }

    void onTick(ModuleContext &context) override {
        auto &inventory = context.inventory();
        const auto now = Clock::now();
        if (inventory.pending() || now < next_) {
            return;
        }
        next_ = now + kInterval;
        std::optional<SlotRef> bestSource;
        std::optional<SlotRef> bestTarget;
        double bestImprovement = 0.0;
        for (int slot = 0; slot < Inventory::kInventorySize; ++slot) {
            const SlotRef source{ContainerKind::Inventory, slot};
            const auto &candidate = inventory.item(source);
            const auto name = nameOf(candidate);
            const auto target = armorSlot(name);
            if (name.empty() || !target || (*target == kChestSlot && moduleEnabled(context, "auto_elytra"))) {
                continue;
            }
            const SlotRef armor{ContainerKind::Armor, *target};
            const auto &current = inventory.item(armor);
            if (enchantmentLevel(current, kBindingCurse) > 0) {
                continue;
            }
            const double improvement = score(name, *target, candidate) - score(nameOf(current), *target, current);
            if (improvement <= 0.0 || (bestSource && improvement <= bestImprovement)) {
                continue;
            }
            bestSource = source;
            bestTarget = armor;
            bestImprovement = improvement;
        }
        if (!bestSource) {
            return;
        }
        if (inventory.item(*bestSource).mNetId == 0) {
            inventory.legacyExchange(*bestSource, *bestTarget);
            return;
        }
        if (nameOf(inventory.item(*bestTarget)).empty()) {
            inventory.take(*bestSource, *bestTarget, 1);
        } else {
            inventory.exchange(*bestSource, *bestTarget);
        }
    }

private:
    Clock::time_point next_{};
};

SOLAR_MODULE(AutoEquip);

}
}
