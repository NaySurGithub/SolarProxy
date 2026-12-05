#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ContainerOpenPacket.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/InventorySlotPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <map>
#include <vector>

namespace solar {
namespace {

constexpr int kContainerSlots = 256;

class ContainerDrop final : public Module {
public:
    ContainerDrop()
        : Module({"container_drop", "ContainerDrop", ModuleCategory::Player,
                  "Drops the whole content of a container on the ground as soon as you open it.", false, {"cdrop"}}) {
        onServerPacket<ContainerOpenPacket>([this](ContainerOpenPacket &, PacketEvent &) { submitted_.clear(); });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) { submitted_.clear(); });
        onServerPacket<ContainerClosePacket>([this](ContainerClosePacket &, PacketEvent &) { submitted_.clear(); });
        onClientPacket<ContainerClosePacket>([this](ContainerClosePacket &, PacketEvent &) { submitted_.clear(); });
        onServerPacket<InventoryContentPacket>([this](InventoryContentPacket &packet, PacketEvent &event) {
            const auto &open = event.context().inventory().openContainer();
            if (open && open->windowId == packet.mContainerId) dropContents(event.context());
        });
        onServerPacket<InventorySlotPacket>([this](InventorySlotPacket &packet, PacketEvent &event) {
            const auto &open = event.context().inventory().openContainer();
            if (open && open->windowId == packet.mContainerId) dropContents(event.context());
        });
    }

    void onEnable(ModuleContext &context) override {
        submitted_.clear();
        dropContents(context);
    }

    void onDisable(ModuleContext &) override { submitted_.clear(); }

private:
    void dropContents(ModuleContext &context) {
        auto &inventory = context.inventory();
        const auto &open = inventory.openContainer();
        if (!open || !storageContainer(open->type) || open->slots.empty()) {
            return;
        }
        std::vector<int> slots;
        for (const auto &[slot, item] : open->slots) {
            const auto previous = submitted_.find(slot);
            if (slot >= 0 && slot < kContainerSlots && !item.isAir() && item.mCount > 0 && item.mNetId != 0 &&
                (previous == submitted_.end() || previous->second != item.mNetId)) {
                slots.push_back(slot);
            }
        }
        for (const int slot : slots) {
            const auto netId = inventory.item({ContainerKind::Open, slot}).mNetId;
            if (!inventory.drop({ContainerKind::Open, slot})) {
                return;
            }
            submitted_[slot] = netId;
        }
    }

    std::map<int, int32_t> submitted_;
};

SOLAR_MODULE(ContainerDrop);

}
}
