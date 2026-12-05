#include "solar/core/Identifiers.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

namespace solar {
namespace {
std::string percent(double value, double maximum) {
    int n = std::isfinite(value) && std::isfinite(maximum) && maximum > 0
                ? static_cast<int>(std::lround(std::clamp(value / maximum, 0.0, 1.0) * 100)) : 0;
    auto s = std::to_string(n); return chat::code('f') + std::string(3 - s.size(), '0') + s;
}
std::string clip(double value, double maximum) {
    const double ratio = std::isfinite(value) && std::isfinite(maximum) && maximum > 0
                           ? std::clamp(value / maximum, 0.0, 1.0) : 0.0;
    char text[16]; std::snprintf(text, sizeof(text), "%.3f", 1.0 - ratio);
    std::string result = text;
    if (result.front() == '0') result.erase(0, 1);
    result.resize(5, '~');
    return chat::code('f') + result;
}
std::optional<int> armorPoints(ModuleContext &c) {
    static const std::map<std::string, std::array<int, 4>> points{
        {"leather", {1,3,2,1}}, {"golden", {2,5,3,1}}, {"chainmail", {2,5,4,1}},
        {"iron", {2,6,5,2}}, {"diamond", {3,8,6,3}}, {"netherite", {3,8,6,3}}};
    const std::array<std::string,4> suffix{"_helmet","_chestplate","_leggings","_boots"};
    int result = 0;
    for (int i=0;i<Inventory::kArmorSize;++i) {
        const auto &item = c.inventory().item({ContainerKind::Armor, i});
        if (item.isAir()) continue;
        const auto name = itemIdentifier(item);
        if (name == "minecraft:elytra") continue;
        if (name == "minecraft:turtle_helmet") { result += 2; continue; }
        bool known = false;
        for (const auto &[material, values] : points) {
            if (name == "minecraft:" + material + suffix[i]) { result += values[i]; known = true; break; }
        }
        if (!known) return std::nullopt;
    }
    return result;
}
class CustomHotbar final : public Module {
public:
    CustomHotbar() : Module({"custom_hotbar", "CustomHotbar", ModuleCategory::Visual,
                            "Custom hotbar and survival bars; turn each part off to restore vanilla"}),
        hotbar_(toggle("hotbar", "Hotbar", true)), health_(toggle("health", "Health", true)),
        food_(toggle("food", "Food", true)), air_(toggle("air", "Air", true)),
        xp_(toggle("xp", "XP", true)), armor_(toggle("armor", "Armor", true)) {
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &p, PacketEvent &e) {
            if (static_cast<uint64_t>(p.mRuntimeActorId) != e.context().world().player().runtimeId) return;
            for (const auto &entry : p.mMetadata.mEntries) {
                if (entry.mId != 7 && entry.mId != 42) continue;
                int value;
                if (entry.mFormat == EntityDataFormat::Short) value = entry.mShortValue;
                else if (entry.mFormat == EntityDataFormat::Int) value = entry.mIntValue;
                else continue;
                if (entry.mId == 7) airSupply_ = value;
                else maxAir_ = std::max(1, value);
            }
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) { airSupply_.reset(); maxAir_=300; });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) { airSupply_.reset(); });
    }
    void onDisable(ModuleContext &c) override { c.automation().hud.hide(HudSection::CustomHotbar); }
    void onTick(ModuleContext &c) override {
        const auto &p = c.world().player();
        auto &hud = c.automation().hud;
        if (!p.initialized || moduleEnabled(c,"ghost")) { hud.hide(HudSection::CustomHotbar); return; }
        const auto armor = armorPoints(c);
        const bool survival = p.gameMode == 0 || p.gameMode == 2;
        auto absorption = p.attributes.find("minecraft:absorption");
        const bool plainHealth = !p.hasEffect(22) && (absorption == p.attributes.end() || absorption->second <= 0);
        std::string flags;
        flags += hotbar_.value() ? 'H' : 'x';
        flags += health_.value() && survival && plainHealth ? 'V' : 'x';
        flags += food_.value() && survival ? 'F' : 'x';
        flags += air_.value() && survival && airSupply_.has_value() ? 'B' : 'x';
        flags += xp_.value() && survival ? 'X' : 'x';
        flags += armor_.value() && survival && armor.has_value() ? 'A' : 'x';
        if (flags == "xxxxxx") { hud.hide(HudSection::CustomHotbar); return; }
        hud.set(HudSection::CustomHotbar, "@b" + flags + percent(p.health,p.maxHealth) + percent(p.hunger,20) +
                percent(armor.value_or(0),20) + percent(airSupply_.value_or(maxAir_),maxAir_) +
                clip(p.health,p.maxHealth) + clip(p.hunger,20) + clip(armor.value_or(0),20) +
                clip(airSupply_.value_or(maxAir_),maxAir_));
    }
private:
    ToggleSetting &hotbar_, &health_, &food_, &air_, &xp_, &armor_;
    std::optional<int> airSupply_;
    int maxAir_ = 300;
};
SOLAR_MODULE(CustomHotbar);
}
}
