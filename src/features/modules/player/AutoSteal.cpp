#include "solar/core/ChatStyle.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"

#include <array>
#include <chrono>
#include <utility>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMinimumDelay = 1;
constexpr int kMaximumDelay = 500;
constexpr int kContainerSlots = 256;
constexpr std::array<std::pair<int, int>, 2> kDestinations = {{{9, 36}, {0, 9}}};

class AutoSteal final : public Module {
public:
    AutoSteal()
        : Module({"auto_steal", "AutoSteal", ModuleCategory::Player,
                  "Automatically steals items from containers you open.", false, {"asteal"}}),
          delay_(integer("delay_ms", "Item Delay (ms)", 50, kMinimumDelay, kMaximumDelay)) {
        setForm(chat::code('6') + "Automatically steal items from containers you open.", false);
        onServerPacket<InventoryContentPacket>([this](InventoryContentPacket &packet, PacketEvent &event) {
            const auto &open = event.context().inventory().openContainer();
            if (open && open->windowId == packet.mContainerId) {
                start(event.context());
            }
        });
        onServerPacket<ContainerClosePacket>([this](ContainerClosePacket &, PacketEvent &) {
            running_ = false;
        });
        onClientPacket<ContainerClosePacket>([this](ContainerClosePacket &, PacketEvent &) {
            running_ = false;
        });
    }

    void onEnable(ModuleContext &context) override {
        start(context);
    }

    void onDisable(ModuleContext &) override {
        running_ = false;
    }

    void onClickTick(ModuleContext &context) override {
        if (!running_ || Clock::now() < next_) {
            return;
        }
        if (!stealNext(context.inventory())) {
            running_ = false;
            return;
        }
        next_ = Clock::now() + std::chrono::milliseconds(delay_.value());
    }

private:
    void start(ModuleContext &context) {
        const auto &open = context.inventory().openContainer();
        if (!open || !storageContainer(open->type) || open->slots.empty()) {
            return;
        }
        running_ = true;
        next_ = Clock::now() + std::chrono::milliseconds(delay_.value());
    }

    static bool stealNext(Inventory &inventory) {
        const auto &open = inventory.openContainer();
        if (!open || !storageContainer(open->type)) {
            return false;
        }
        std::optional<SlotRef> source;
        for (const auto &[slot, stack] : open->slots) {
            if (slot >= 0 && slot < kContainerSlots && !stack.isAir() && stack.mCount > 0 && stack.mNetId != 0) {
                source = SlotRef{ContainerKind::Open, slot};
                break;
            }
        }
        if (!source) {
            return false;
        }
        for (const auto &[first, last] : kDestinations) {
            for (int slot = first; slot < last; ++slot) {
                const SlotRef destination{ContainerKind::Inventory, slot};
                if (inventory.item(destination).isAir()) {
                    return inventory.take(*source, destination, 0);
                }
            }
        }
        return false;
    }

    IntegerSetting &delay_;
    bool running_ = false;
    Clock::time_point next_{};
};

SOLAR_MODULE(AutoSteal);

}
}
