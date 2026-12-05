#include "solar/core/ChatStyle.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/InteractPacket.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kDropInterval{250};
constexpr size_t kMaximumLength = 2048;
const std::string kNamespace = "minecraft:";

std::string normalize(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    const auto first = name.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    name = name.substr(first, name.find_last_not_of(" \t") - first + 1);
    if (name.compare(0, kNamespace.size(), kNamespace) == 0) {
        name = name.substr(kNamespace.size());
    }
    return name;
}

std::set<std::string> itemSet(const std::string &raw) {
    std::set<std::string> items;
    std::stringstream stream(raw);
    std::string part;
    while (std::getline(stream, part, ',')) {
        if (auto name = normalize(part); !name.empty()) {
            items.insert(name);
        }
    }
    return items;
}

std::string joined(const std::set<std::string> &items, const std::string &separator) {
    std::string result;
    for (const auto &item : items) {
        if (!result.empty()) {
            result += separator;
        }
        result += item;
    }
    return result;
}

class InventoryManager final : public Module {
public:
    InventoryManager()
        : Module({"inventory_manager", "InventoryManager", ModuleCategory::Player,
                  "auto-drop selected item types while your inventory is open", false, {"im", "invmanager"}}),
          items_(text("items", "Items", "", kMaximumLength)) {
        setUsages({"list", "edit <item>"});
        onClientPacket<InteractPacket>([this](InteractPacket &packet, PacketEvent &) {
            if (packet.mAction == InteractPacket::Action::OpenInventory) {
                open_ = true;
            }
        });
        onClientPacket<ContainerClosePacket>([this](ContainerClosePacket &, PacketEvent &) {
            open_ = false;
        });
        onServerPacket<ContainerClosePacket>([this](ContainerClosePacket &, PacketEvent &) {
            open_ = false;
        });
    }

    void onDisable(ModuleContext &) override {
        open_ = false;
        nextDrop_ = {};
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (!open_ || now < nextDrop_) {
            return;
        }
        nextDrop_ = now + kDropInterval;
        const auto items = itemSet(items_.value());
        if (items.empty()) {
            return;
        }
        auto &inventory = context.inventory();
        std::vector<int> targets;
        for (int slot = 0; slot < inventory.size(ContainerKind::Inventory); ++slot) {
            const auto &item = inventory.item({ContainerKind::Inventory, slot});
            if (item.isAir() || item.mCount == 0 || item.mNetId == 0) {
                continue;
            }
            if (items.count(normalize(itemIdentifier(item))) != 0) {
                targets.push_back(slot);
            }
        }
        for (const int slot : targets) {
            if (!inventory.drop({ContainerKind::Inventory, slot})) {
                return;
            }
        }
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        const auto action = normalize(arguments.front());
        const std::string prefix = chat::code('6') + "InventoryManager " + chat::code('7');
        if (action == "list") {
            const auto items = itemSet(items_.value());
            context.message(items.empty() ? prefix + tr(context, "list is empty")
                                          : prefix + trf(context, "items: {0}", {chat::code('f') + joined(items, ", ")}));
            return true;
        }
        if (action != "edit") {
            return false;
        }
        auto *host = context.moduleHost();
        if (arguments.size() < 2 || host == nullptr) {
            context.message(prefix + trf(context, "usage: {0}", {chat::code('f') + ".invmanager edit <item>"}));
            return true;
        }
        const auto name = normalize(arguments[1]);
        if (name.empty()) {
            context.message(prefix + tr(context, "invalid item"));
            return true;
        }
        auto items = itemSet(items_.value());
        const bool added = items.insert(name).second;
        if (!added) {
            items.erase(name);
        }
        const auto value = joined(items, ",");
        if (value.size() > kMaximumLength) {
            context.message(prefix + tr(context, "list too long (max 2048 characters)"));
            return true;
        }
        host->setSetting(*this, items_, value);
        context.message(prefix + trf(context, added ? "added {0}" : "removed {0}", {chat::code('f') + name}));
        return true;
    }

private:
    TextSetting &items_;
    bool open_ = false;
    Clock::time_point nextDrop_{};
};

SOLAR_MODULE(InventoryManager);

}
}
