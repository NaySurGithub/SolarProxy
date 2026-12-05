#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace solar {
namespace {

constexpr uint32_t kEmptyGlyph = 0xF000;
constexpr uint32_t kCountGlyphs = 0xF500;
constexpr int kColumns = 9;
constexpr int kRows = 3;

const std::unordered_map<std::string, uint32_t> &glyphs() {
    static const std::unordered_map<std::string, uint32_t> kGlyphs = {
#include "ItemGlyphs.inc"
    };
    return kGlyphs;
}

void appendUtf8(std::string &out, uint32_t codePoint) {
    out += static_cast<char>(0xE0 | (codePoint >> 12));
    out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (codePoint & 0x3F));
}

class InventoryHud final : public Module {
public:
    InventoryHud()
        : Module({"inventory_hud", "InventoryHUD", ModuleCategory::Visual,
                  "Shows the items of your inventory (above the hotbar) on the HUD", false, {"invhud"}}),
          positionX_(integer("pos_x", "Position X", HudChannel::kGridColumns - 1, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", HudChannel::kGridRows - 1, 0, HudChannel::kGridRows - 1)) {
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Inventory);
    }

    void onTick(ModuleContext &context) override {
        auto &inventory = context.inventory();
        std::string icons;
        std::string counts;
        bool empty = true;
        for (int index = 0; index < kRows * kColumns; ++index) {
            const auto &item = inventory.item(SlotRef{ContainerKind::Inventory, Inventory::kHotbarSize + index});
            uint32_t icon = kEmptyGlyph;
            int count = 0;
            if (!item.isAir() && item.mCount > 0) {
                empty = false;
                const auto found = glyphs().find(itemIdentifier(item));
                icon = found == glyphs().end() ? kEmptyGlyph : found->second;
                count = item.mCount;
            }
            appendUtf8(icons, icon);
            appendUtf8(counts, kCountGlyphs + static_cast<uint32_t>(count > 255 ? 255 : count));
        }
        if (empty) {
            context.automation().hud.hide(HudSection::Inventory);
            return;
        }
        context.automation().hud.set(HudSection::Inventory,
                                     "@i" + HudChannel::cell(positionX_.value(), positionY_.value()) + icons + counts);
    }

private:
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
};

SOLAR_MODULE(InventoryHud);

}
}
