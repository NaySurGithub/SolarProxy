#pragma once

#include "solar/interface/module/ModuleContext.h"

#include "Core/Math/Vector3i.h"
#include "Protocol/Types/ContainerSlotType.h"
#include "Protocol/Types/ContainerType.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/ItemStackRequest.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class ContainerClosePacket;
class ContainerOpenPacket;
class InventoryContentPacket;
class InventorySlotPacket;
class ItemStackRequestPacket;
class ItemStackResponsePacket;
class ItemStackResponseEntry;
class MobEquipmentPacket;
class PlayerAuthInputPacket;
class PlayerHotbarPacket;

namespace solar {

enum class ContainerKind {
    Inventory,
    Armor,
    Offhand,
    Cursor,
    Open
};

struct SlotRef {
    ContainerKind container = ContainerKind::Inventory;
    int slot = 0;

    bool operator<(const SlotRef &other) const;
    bool operator==(const SlotRef &other) const;
    bool operator!=(const SlotRef &other) const;
};

std::string toString(const SlotRef &slot);
std::optional<SlotRef> parseSlot(const std::string &text);
std::string itemIdentifier(const ItemStack &item);
bool consumableItem(const std::string &identifier);
bool goldenAppleItem(const std::string &identifier);
bool foodItem(const std::string &identifier);
bool storageContainer(ContainerType type);

struct OpenContainer {
    int windowId = 0;
    ContainerType type = ContainerType::None;
    Vector3i position;
    int64_t uniqueActorId = -1;
    ContainerSlotType slotType = ContainerSlotType::LevelEntity;
    std::map<int, ItemStack> slots;
};

enum class RequestStatus {
    Pending,
    Accepted,
    Rejected
};

enum class SlotNaming {
    Combined,
    Split
};

enum class InventoryVerdict {
    Forward,
    Rewritten,
    Consumed
};

class Inventory {
public:
    static constexpr int kHotbarSize = 9;
    static constexpr int kInventorySize = 36;
    static constexpr int kArmorSize = 4;

    explicit Inventory(ModuleContext &context);

    static bool observes(PacketDirection direction, MinecraftPacketIds id);
    InventoryVerdict observe(PacketDirection direction, Packet &packet);

    const ItemStack &item(const SlotRef &slot) const;
    const ItemStack &heldItem() const;
    int selectedSlot() const;
    bool pending() const;
    int size(ContainerKind container) const;
    const std::optional<OpenContainer> &openContainer() const;

    std::optional<SlotRef> find(const std::string &identifier) const;
    std::optional<SlotRef> find(const std::function<bool(const ItemStack &)> &predicate,
                                ContainerKind container = ContainerKind::Inventory) const;
    std::optional<SlotRef> firstEmpty(ContainerKind container = ContainerKind::Inventory) const;
    int count(const std::string &identifier) const;

    bool select(int hotbarSlot);
    bool equip(int hotbarSlot, bool showClient);
    bool swapIntoHotbar(int from, int hotbarSlot);
    bool move(const SlotRef &from, const SlotRef &to, int count = 0);
    bool swap(const SlotRef &first, const SlotRef &second);
    bool drop(const SlotRef &slot, int count = 0);
    bool take(const SlotRef &from, const SlotRef &to, int count);
    bool exchange(const SlotRef &first, const SlotRef &second, SlotNaming naming = SlotNaming::Combined);
    bool moveToHotbar(int from, int hotbarSlot);
    std::optional<int> findSlot(int first, int last, const std::function<bool(const ItemStack &)> &predicate) const;
    std::optional<int> emptyHotbarSlot() const;
    void assume(const SlotRef &slot, const ItemStack &stack);
    std::optional<int32_t> place(const SlotRef &from, const SlotRef &to);
    std::optional<int32_t> takeToCursor(const SlotRef &from, int count);
    RequestStatus requestStatus(int32_t requestId);
    void forgetRequest(int32_t requestId);
    std::optional<OpenContainer> closeOpenContainer();
    bool legacyExchange(const SlotRef &first, const SlotRef &second);
    bool hold(const std::string &identifier);

private:
    struct Prediction {
        std::map<SlotRef, ItemStack> items;
        std::map<SlotRef, ItemStack> revert;
        bool own = false;
        std::chrono::steady_clock::time_point sent;
    };

    void expire();

    void reset();
    void inventoryContent(const InventoryContentPacket &packet);
    void inventorySlot(const InventorySlotPacket &packet);
    void containerOpen(const ContainerOpenPacket &packet);
    void containerClose(const ContainerClosePacket &packet);
    void playerHotbar(const PlayerHotbarPacket &packet);
    void mobEquipment(PacketDirection direction, const MobEquipmentPacket &packet);
    void itemStackRequest(const ItemStackRequestPacket &packet);
    void authInput(const PlayerAuthInputPacket &packet);
    InventoryVerdict itemStackResponse(ItemStackResponsePacket &packet);
    void applyResponse(const ItemStackResponseEntry &entry, const Prediction &prediction);

    Prediction predict(const ItemStackRequest &request);
    ItemStack predicted(const Prediction &prediction, const ItemStackRequestSlotData &data,
                        const std::vector<ItemStack> &created);
    void store(Prediction &prediction, const ItemStackRequestSlotData &data, ItemStack item);
    void track(const ItemStackRequest &request);
    bool submit(ItemStackRequestAction action);
    bool commit(ItemStackRequestAction action, const std::map<SlotRef, ItemStack> &after);
    ItemStackRequestSlotData transferData(const SlotRef &slot) const;
    void restore(const Prediction &prediction);

    std::optional<SlotRef> resolve(ContainerSlotType type, int slot);
    std::optional<SlotRef> resolveWindow(int containerId, int slot) const;
    ItemStack *mutableItem(const SlotRef &slot);
    ItemStackRequestSlotData slotData(const SlotRef &slot) const;
    std::optional<int> containerId(const SlotRef &slot) const;
    void syncToPlayer(const SlotRef &slot);

    ModuleContext &context_;
    std::array<ItemStack, kInventorySize> inventory_;
    std::array<ItemStack, kArmorSize> armor_;
    ItemStack offhand_;
    ItemStack cursor_;
    int selected_ = 0;
    std::optional<OpenContainer> open_;
    std::map<int32_t, Prediction> pending_;
    std::map<int32_t, bool> results_;
    int32_t nextRequestId_;
};

}
