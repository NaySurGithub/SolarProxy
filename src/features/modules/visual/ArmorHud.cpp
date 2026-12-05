#include "solar/core/ChatStyle.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Core/NBT/Tag.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr size_t kIconWidth = 20;
constexpr size_t kValueWidth = 10;

std::string field(char color, const std::string &value, size_t width) {
    const auto code = chat::code(color);
    return code + HudChannel::text(value, width - code.size());
}

std::string shortName(const std::string &identifier) {
    return identifier.rfind("minecraft:", 0) == 0 ? identifier.substr(10) : identifier;
}

std::string material(const std::string &name) {
    const auto separator = name.find('_');
    const auto prefix = name.substr(0, separator);
    if (prefix == "golden") {
        return "gold" + name.substr(separator);
    }
    if (prefix == "wooden") {
        return "wood" + name.substr(separator);
    }
    return name;
}

struct ItemInfo {
    std::string texture;
    int durability = 0;
};

std::optional<ItemInfo> itemInfo(const std::string &name) {
    static const std::map<std::string, std::array<int, 4>> kArmor = {
        {"leather", {55, 80, 75, 65}},       {"chainmail", {165, 240, 225, 195}}, {"iron", {165, 240, 225, 195}},
        {"golden", {77, 112, 105, 91}},      {"copper", {121, 176, 165, 143}},    {"diamond", {363, 528, 495, 429}},
        {"netherite", {407, 592, 555, 481}}};
    static const std::map<std::string, int> kTools = {{"wooden", 59},   {"stone", 131},   {"iron", 250},
                                                      {"golden", 32},   {"copper", 190},  {"diamond", 1561},
                                                      {"netherite", 2031}};
    static const std::map<std::string, ItemInfo> kOthers = {
        {"turtle_helmet", {"turtle_helmet", 275}}, {"elytra", {"elytra", 432}},
        {"bow", {"bow_standby", 384}},             {"crossbow", {"crossbow_standby", 465}},
        {"trident", {"trident", 250}},             {"mace", {"mace", 500}},
        {"totem_of_undying", {"totem", 0}},        {"ender_pearl", {"ender_pearl", 0}},
        {"golden_apple", {"apple_golden", 0}},     {"enchanted_golden_apple", {"apple_golden", 0}},
        {"apple", {"apple", 0}}};
    if (const auto found = kOthers.find(name); found != kOthers.end()) {
        return found->second;
    }
    const auto separator = name.find('_');
    if (separator == std::string::npos) {
        return std::nullopt;
    }
    const auto prefix = name.substr(0, separator);
    const auto kind = name.substr(separator + 1);
    static const std::array<const char *, 4> kPieces = {"helmet", "chestplate", "leggings", "boots"};
    for (size_t piece = 0; piece < kPieces.size(); ++piece) {
        if (kind == kPieces[piece]) {
            const auto found = kArmor.find(prefix);
            return found == kArmor.end() ? std::nullopt
                                         : std::optional<ItemInfo>(ItemInfo{material(name), found->second[piece]});
        }
    }
    if (kind == "sword" || kind == "pickaxe" || kind == "axe" || kind == "shovel" || kind == "hoe") {
        const auto found = kTools.find(prefix);
        return found == kTools.end() ? std::nullopt
                                     : std::optional<ItemInfo>(ItemInfo{material(name), found->second});
    }
    return std::nullopt;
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

std::string slot(const ItemStack &item) {
    if (item.isAir()) {
        return std::string(kIconWidth, '~') + field('f', {}, kValueWidth);
    }
    const auto info = itemInfo(shortName(itemIdentifier(item)));
    std::string result = HudChannel::text(info ? info->texture : std::string(), kIconWidth);
    if (info && info->durability > 0) {
        const int left = std::max(0, info->durability - damageOf(item));
        const double ratio = static_cast<double>(left) / info->durability;
        const char color = ratio > 0.5 ? 'a' : ratio > 0.2 ? 'e' : 'c';
        return result + field(color, std::to_string(left), kValueWidth);
    }
    return result + field('f', item.mCount > 1 ? std::to_string(item.mCount) : std::string(), kValueWidth);
}

class ArmorHud final : public Module {
public:
    ArmorHud()
        : Module({"armor_hud", "ArmorHUD", ModuleCategory::Visual,
                  "Shows your armor and held item with their durability on the HUD", false, {"armor"}}),
          positionX_(integer("pos_x", "Position X", 0, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", 2, 0, HudChannel::kGridRows - 1)) {
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Armor);
    }

    void onTick(ModuleContext &context) override {
        auto &inventory = context.inventory();
        bool empty = inventory.heldItem().isAir();
        for (int piece = 0; piece < Inventory::kArmorSize; ++piece) {
            empty = empty && inventory.item(SlotRef{ContainerKind::Armor, piece}).isAir();
        }
        if (empty) {
            context.automation().hud.hide(HudSection::Armor);
            return;
        }
        std::string section = "@r" + HudChannel::cell(positionX_.value(), positionY_.value());
        for (int piece = 0; piece < Inventory::kArmorSize; ++piece) {
            section += slot(inventory.item(SlotRef{ContainerKind::Armor, piece}));
        }
        section += slot(inventory.heldItem());
        context.automation().hud.set(HudSection::Armor, section);
    }

private:
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
};

SOLAR_MODULE(ArmorHud);

}
}
