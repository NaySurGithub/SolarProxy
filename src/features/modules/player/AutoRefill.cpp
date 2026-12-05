#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kCooldown{400};
const std::string kNamespace = "minecraft:";

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

class AutoRefill final : public Module {
public:
    AutoRefill()
        : Module({"auto_refill", "AutoRefill", ModuleCategory::Player,
                  "Keeps a hotbar slot stocked with an item taken from the inventory.", false, {"refill"}}),
          slot_(integer("slot", "Hotbar Slot", 1, 1, Inventory::kHotbarSize)), item_(text("item", "Item", "", 128)) {
    }

    void onDisable(ModuleContext &) override {
        lastMove_.reset();
    }

    void onTick(ModuleContext &context) override {
        const int slot = slot_.value() - 1;
        if (slot < 0 || slot >= Inventory::kHotbarSize) {
            return;
        }
        auto want = lowered(trimmed(item_.value()));
        if (want.empty()) {
            return;
        }
        if (want.find(':') == std::string::npos) {
            want = kNamespace + want;
        }
        auto &inventory = context.inventory();
        const auto &current = inventory.item({ContainerKind::Inventory, slot});
        if (current.mCount != 0 && !current.isAir()) {
            lastMove_.reset();
            return;
        }
        if (lastMove_ && Clock::now() - *lastMove_ < kCooldown) {
            return;
        }
        const auto from = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize,
                                             [&want](const ItemStack &item) {
                                                 return item.mCount > 0 && lowered(itemIdentifier(item)) == want;
                                             });
        if (!from) {
            return;
        }
        lastMove_ = Clock::now();
        inventory.moveToHotbar(*from, slot);
    }

private:
    IntegerSetting &slot_;
    TextSetting &item_;
    std::optional<Clock::time_point> lastMove_;
};

SOLAR_MODULE(AutoRefill);

}
}
