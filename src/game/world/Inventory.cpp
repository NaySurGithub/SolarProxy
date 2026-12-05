#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/ContainerOpenPacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/InventorySlotPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/ItemStackResponsePacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/PlayerHotbarPacket.h"

#include <algorithm>
#include <cctype>
#include <array>
#include <iterator>
#include <set>
#include <tuple>

namespace solar {
namespace {

constexpr int kInventoryWindow = 0;
constexpr int kOffhandWindow = 119;
constexpr int kArmorWindow = 120;
constexpr int kUiWindow = 124;
constexpr int32_t kFirstRequestId = -1000000001;
constexpr int32_t kLastRequestId = -2147483645;
constexpr int32_t kRequestIdStep = 2;
constexpr int32_t kResponseOk = 0;
constexpr std::chrono::seconds kPendingLifetime{5};
constexpr int kMaximumStackCount = 255;
constexpr size_t kMaximumResults = 64;

const ItemStack kAir = ItemStack::air();

const std::map<std::string, SlotRef> kNamedSlots = {
    {"offhand", {ContainerKind::Offhand, 0}},  {"cursor", {ContainerKind::Cursor, 0}},
    {"head", {ContainerKind::Armor, 0}},       {"helmet", {ContainerKind::Armor, 0}},
    {"chest", {ContainerKind::Armor, 1}},      {"chestplate", {ContainerKind::Armor, 1}},
    {"legs", {ContainerKind::Armor, 2}},       {"leggings", {ContainerKind::Armor, 2}},
    {"feet", {ContainerKind::Armor, 3}},       {"boots", {ContainerKind::Armor, 3}},
};

const std::array<std::string, Inventory::kArmorSize> kArmorNames = {"head", "chest", "legs", "feet"};

std::string normalizeIdentifier(const std::string &identifier) {
    std::string result;
    result.reserve(identifier.size());
    for (const char character : identifier) {
        result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(character))));
    }
    if (result.find(':') == std::string::npos) {
        result = "minecraft:" + result;
    }
    return result;
}

std::optional<int> parseIndex(const std::string &text) {
    if (text.empty() || !std::all_of(text.begin(), text.end(), [](char character) {
            return std::isdigit(static_cast<unsigned char>(character)) != 0;
        })) {
        return std::nullopt;
    }
    try {
        return std::stoi(text);
    } catch (const std::out_of_range &) {
        return std::nullopt;
    }
}

bool stackable(const ItemStack &first, const ItemStack &second) {
    return itemIdentifier(first) == itemIdentifier(second) && first.mDamage == second.mDamage;
}

}

bool SlotRef::operator<(const SlotRef &other) const {
    return std::tie(container, slot) < std::tie(other.container, other.slot);
}

bool SlotRef::operator==(const SlotRef &other) const {
    return container == other.container && slot == other.slot;
}

bool SlotRef::operator!=(const SlotRef &other) const {
    return !(*this == other);
}

std::string toString(const SlotRef &slot) {
    switch (slot.container) {
    case ContainerKind::Inventory:
        return std::to_string(slot.slot);
    case ContainerKind::Armor:
        return slot.slot >= 0 && slot.slot < Inventory::kArmorSize ? kArmorNames[slot.slot] : "armor";
    case ContainerKind::Offhand:
        return "offhand";
    case ContainerKind::Cursor:
        return "cursor";
    case ContainerKind::Open:
        return "c" + std::to_string(slot.slot);
    }
    return "?";
}

std::optional<SlotRef> parseSlot(const std::string &text) {
    std::string lower;
    for (const char character : text) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(character))));
    }
    const auto named = kNamedSlots.find(lower);
    if (named != kNamedSlots.end()) {
        return named->second;
    }
    if (!lower.empty() && lower.front() == 'c') {
        if (const auto index = parseIndex(lower.substr(1))) {
            return SlotRef{ContainerKind::Open, *index};
        }
        return std::nullopt;
    }
    if (const auto index = parseIndex(lower)) {
        if (*index < Inventory::kInventorySize) {
            return SlotRef{ContainerKind::Inventory, *index};
        }
    }
    return std::nullopt;
}

std::string itemIdentifier(const ItemStack &item) {
    return item.mDefinition == nullptr ? std::string("minecraft:air") : item.mDefinition->getIdentifier();
}

const std::array<const char *, 2> kGapples = {"minecraft:golden_apple", "minecraft:enchanted_golden_apple"};
const std::array<const char *, 37> kFoods = {
    "minecraft:apple",          "minecraft:baked_potato",    "minecraft:beetroot",       "minecraft:beetroot_soup",
    "minecraft:bread",          "minecraft:chorus_fruit",    "minecraft:cooked_chicken", "minecraft:cooked_cod",
    "minecraft:cooked_mutton",  "minecraft:cooked_porkchop", "minecraft:cooked_rabbit",  "minecraft:cooked_salmon",
    "minecraft:cookie",         "minecraft:dried_kelp",      "minecraft:glow_berries",   "minecraft:golden_carrot",
    "minecraft:honey_bottle",   "minecraft:melon_slice",     "minecraft:mushroom_stew",  "minecraft:poisonous_potato",
    "minecraft:potato",         "minecraft:pumpkin_pie",     "minecraft:rabbit_stew",    "minecraft:rotten_flesh",
    "minecraft:spider_eye",     "minecraft:suspicious_stew", "minecraft:sweet_berries",  "minecraft:beef",
    "minecraft:chicken",        "minecraft:mutton",          "minecraft:porkchop",       "minecraft:rabbit",
    "minecraft:cod",            "minecraft:salmon",          "minecraft:tropical_fish",  "minecraft:pufferfish",
    "minecraft:carrot"};

bool storageContainer(ContainerType type) {
    switch (type) {
    case ContainerType::Container:
    case ContainerType::Dispenser:
    case ContainerType::Dropper:
    case ContainerType::Hopper:
    case ContainerType::MinecartChest:
    case ContainerType::MinecartHopper:
    case ContainerType::ChestBoat:
    case ContainerType::DecoratedPot:
    case ContainerType::Crafter:
        return true;
    default:
        return false;
    }
}

bool goldenAppleItem(const std::string &identifier) {
    return std::find(kGapples.begin(), kGapples.end(), identifier) != kGapples.end();
}

bool foodItem(const std::string &identifier) {
    return !identifier.empty() && !goldenAppleItem(identifier) &&
           std::find(kFoods.begin(), kFoods.end(), identifier) != kFoods.end();
}

bool consumableItem(const std::string &identifier) {
    static const std::set<std::string> consumables = {
        "minecraft:apple",          "minecraft:baked_potato",    "minecraft:beef",
        "minecraft:cooked_beef",    "minecraft:beetroot",        "minecraft:beetroot_soup",
        "minecraft:bread",          "minecraft:milk_bucket",     "minecraft:chicken",
        "minecraft:cooked_chicken", "minecraft:cod",             "minecraft:cooked_cod",
        "minecraft:cookie",         "minecraft:dried_kelp",      "minecraft:enchanted_golden_apple",
        "minecraft:golden_apple",   "minecraft:golden_carrot",   "minecraft:honey_bottle",
        "minecraft:melon_slice",    "minecraft:mushroom_stew",   "minecraft:mutton",
        "minecraft:cooked_mutton",  "minecraft:poisonous_potato", "minecraft:porkchop",
        "minecraft:cooked_porkchop", "minecraft:potion",         "minecraft:pufferfish",
        "minecraft:pumpkin_pie",    "minecraft:rabbit",          "minecraft:cooked_rabbit",
        "minecraft:rabbit_stew",    "minecraft:rotten_flesh",    "minecraft:salmon",
        "minecraft:cooked_salmon",  "minecraft:spider_eye",      "minecraft:suspicious_stew",
        "minecraft:tropical_fish",  "minecraft:carrot",          "minecraft:potato",
        "minecraft:sweet_berries"};
    return consumables.count(identifier) != 0;
}

Inventory::Inventory(ModuleContext &context) : context_(context), nextRequestId_(0) {
    reset();
}

bool Inventory::observes(PacketDirection direction, MinecraftPacketIds id) {
    if (direction == PacketDirection::ClientToServer) {
        switch (id) {
        case MinecraftPacketIds::ItemStackRequest:
        case MinecraftPacketIds::MobEquipment:
        case MinecraftPacketIds::ContainerClose:
        case MinecraftPacketIds::PlayerAuthInput:
            return true;
        default:
            return false;
        }
    }
    switch (id) {
    case MinecraftPacketIds::StartGame:
    case MinecraftPacketIds::InventoryContent:
    case MinecraftPacketIds::InventorySlot:
    case MinecraftPacketIds::ContainerOpen:
    case MinecraftPacketIds::ContainerClose:
    case MinecraftPacketIds::PlayerHotbar:
    case MinecraftPacketIds::MobEquipment:
    case MinecraftPacketIds::ItemStackResponse:
        return true;
    default:
        return false;
    }
}

InventoryVerdict Inventory::observe(PacketDirection direction, Packet &packet) {
    expire();
    if (direction == PacketDirection::ClientToServer) {
        switch (packet.getId()) {
        case MinecraftPacketIds::ItemStackRequest:
            itemStackRequest(static_cast<const ItemStackRequestPacket &>(packet));
            break;
        case MinecraftPacketIds::MobEquipment:
            mobEquipment(direction, static_cast<const MobEquipmentPacket &>(packet));
            break;
        case MinecraftPacketIds::ContainerClose:
            containerClose(static_cast<const ContainerClosePacket &>(packet));
            break;
        case MinecraftPacketIds::PlayerAuthInput:
            authInput(static_cast<const PlayerAuthInputPacket &>(packet));
            break;
        default:
            break;
        }
        return InventoryVerdict::Forward;
    }
    switch (packet.getId()) {
    case MinecraftPacketIds::StartGame:
        reset();
        break;
    case MinecraftPacketIds::InventoryContent:
        inventoryContent(static_cast<const InventoryContentPacket &>(packet));
        break;
    case MinecraftPacketIds::InventorySlot:
        inventorySlot(static_cast<const InventorySlotPacket &>(packet));
        break;
    case MinecraftPacketIds::ContainerOpen:
        containerOpen(static_cast<const ContainerOpenPacket &>(packet));
        break;
    case MinecraftPacketIds::ContainerClose:
        containerClose(static_cast<const ContainerClosePacket &>(packet));
        break;
    case MinecraftPacketIds::PlayerHotbar:
        playerHotbar(static_cast<const PlayerHotbarPacket &>(packet));
        break;
    case MinecraftPacketIds::MobEquipment:
        mobEquipment(direction, static_cast<const MobEquipmentPacket &>(packet));
        break;
    case MinecraftPacketIds::ItemStackResponse:
        return itemStackResponse(static_cast<ItemStackResponsePacket &>(packet));
    default:
        break;
    }
    return InventoryVerdict::Forward;
}

const ItemStack &Inventory::item(const SlotRef &slot) const {
    switch (slot.container) {
    case ContainerKind::Inventory:
        return slot.slot >= 0 && slot.slot < kInventorySize ? inventory_[slot.slot] : kAir;
    case ContainerKind::Armor:
        return slot.slot >= 0 && slot.slot < kArmorSize ? armor_[slot.slot] : kAir;
    case ContainerKind::Offhand:
        return offhand_;
    case ContainerKind::Cursor:
        return cursor_;
    case ContainerKind::Open:
        if (open_) {
            const auto found = open_->slots.find(slot.slot);
            if (found != open_->slots.end()) {
                return found->second;
            }
        }
        return kAir;
    }
    return kAir;
}

const ItemStack &Inventory::heldItem() const {
    return inventory_[selected_];
}

int Inventory::selectedSlot() const {
    return selected_;
}

int Inventory::size(ContainerKind container) const {
    switch (container) {
    case ContainerKind::Inventory:
        return kInventorySize;
    case ContainerKind::Armor:
        return kArmorSize;
    case ContainerKind::Offhand:
    case ContainerKind::Cursor:
        return 1;
    case ContainerKind::Open:
        return open_ && !open_->slots.empty() ? open_->slots.rbegin()->first + 1 : 0;
    }
    return 0;
}

const std::optional<OpenContainer> &Inventory::openContainer() const {
    return open_;
}

std::optional<SlotRef> Inventory::find(const std::string &identifier) const {
    const auto wanted = normalizeIdentifier(identifier);
    return find([&wanted](const ItemStack &stack) {
        return itemIdentifier(stack) == wanted;
    });
}

std::optional<SlotRef> Inventory::find(const std::function<bool(const ItemStack &)> &predicate,
                                       ContainerKind container) const {
    const int slots = size(container);
    for (int index = 0; index < slots; ++index) {
        const SlotRef slot{container, index};
        const auto &stack = item(slot);
        if (!stack.isAir() && predicate(stack)) {
            return slot;
        }
    }
    return std::nullopt;
}

std::optional<SlotRef> Inventory::firstEmpty(ContainerKind container) const {
    const int slots = size(container);
    for (int index = 0; index < slots; ++index) {
        const SlotRef slot{container, index};
        if (item(slot).isAir()) {
            return slot;
        }
    }
    return std::nullopt;
}

int Inventory::count(const std::string &identifier) const {
    const auto wanted = normalizeIdentifier(identifier);
    int total = 0;
    for (const auto &stack : inventory_) {
        if (!stack.isAir() && itemIdentifier(stack) == wanted) {
            total += stack.mCount;
        }
    }
    return total;
}

bool Inventory::pending() const {
    const auto now = std::chrono::steady_clock::now();
    return std::any_of(pending_.begin(), pending_.end(), [now](const auto &entry) {
        return now - entry.second.sent < kPendingLifetime;
    });
}

void Inventory::expire() {
    const auto now = std::chrono::steady_clock::now();
    auto entry = pending_.begin();
    while (entry != pending_.end()) {
        if (now - entry->second.sent < kPendingLifetime) {
            ++entry;
            continue;
        }
        if (entry->second.own) {
            results_[entry->first] = false;
            restore(entry->second);
            for (const auto &[slot, stack] : entry->second.items) {
                syncToPlayer(slot);
            }
        }
        entry = pending_.erase(entry);
    }
}

bool Inventory::select(int hotbarSlot) {
    if (hotbarSlot < 0 || hotbarSlot >= kHotbarSize) {
        return false;
    }
    selected_ = hotbarSlot;
    MobEquipmentPacket equipment;
    equipment.mRuntimeActorId = static_cast<int64_t>(context_.world().player().runtimeId);
    equipment.mItem = inventory_[hotbarSlot];
    equipment.mInventorySlot = hotbarSlot;
    equipment.mHotbarSlot = hotbarSlot;
    equipment.mContainerId = kInventoryWindow;
    context_.sendToServer(equipment);
    PlayerHotbarPacket hotbar;
    hotbar.mSelectedHotbarSlot = hotbarSlot;
    hotbar.mContainerId = kInventoryWindow;
    hotbar.mSelectHotbarSlot = true;
    context_.sendToPlayer(hotbar);
    return true;
}

bool Inventory::move(const SlotRef &from, const SlotRef &to, int count) {
    if (from == to || !containerId(from) || !containerId(to)) {
        return false;
    }
    const auto &source = item(from);
    if (source.isAir()) {
        return false;
    }
    const int amount = count <= 0 || count > source.mCount ? source.mCount : count;
    const auto &destination = item(to);
    if (!destination.isAir() && !stackable(source, destination)) {
        return amount == source.mCount && swap(from, to);
    }
    ItemStackRequestAction action;
    action.mType = to.container == ContainerKind::Cursor ? ItemStackRequestActionType::Take
                                                         : ItemStackRequestActionType::Place;
    action.mCount = amount;
    action.mSource = slotData(from);
    action.mDestination = slotData(to);
    return submit(std::move(action));
}

bool Inventory::swap(const SlotRef &first, const SlotRef &second) {
    if (first == second || !containerId(first) || !containerId(second)) {
        return false;
    }
    if (item(first).isAir() || item(second).isAir()) {
        return item(first).isAir() ? move(second, first) : move(first, second);
    }
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Swap;
    action.mSource = slotData(first);
    action.mDestination = slotData(second);
    return submit(std::move(action));
}

bool Inventory::equip(int hotbarSlot, bool showClient) {
    if (hotbarSlot < 0 || hotbarSlot >= kHotbarSize) {
        return false;
    }
    MobEquipmentPacket equipment;
    equipment.mRuntimeActorId = static_cast<int64_t>(context_.world().player().runtimeId);
    equipment.mItem = inventory_[hotbarSlot];
    equipment.mInventorySlot = hotbarSlot;
    equipment.mHotbarSlot = hotbarSlot;
    equipment.mContainerId = kInventoryWindow;
    context_.sendToServer(equipment);
    if (showClient) {
        context_.sendToPlayer(equipment);
        selected_ = hotbarSlot;
    }
    return true;
}

bool Inventory::swapIntoHotbar(int from, int hotbarSlot) {
    const SlotRef source{ContainerKind::Inventory, from};
    const SlotRef destination{ContainerKind::Inventory, hotbarSlot};
    if (hotbarSlot < 0 || hotbarSlot >= kHotbarSize || from == hotbarSlot || !containerId(source)) {
        return false;
    }
    const auto moved = item(source);
    const auto replaced = item(destination);
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Swap;
    action.mSource = slotData(source);
    action.mDestination = slotData(destination);
    if (!submit(std::move(action))) {
        return false;
    }
    inventory_[hotbarSlot] = moved;
    inventory_[from] = replaced;
    InventorySlotPacket target;
    target.mContainerId = kInventoryWindow;
    target.mSlot = hotbarSlot;
    target.mItem = moved;
    context_.sendToPlayer(target);
    InventorySlotPacket origin;
    origin.mContainerId = kInventoryWindow;
    origin.mSlot = from;
    origin.mItem = replaced;
    context_.sendToPlayer(origin);
    return true;
}

bool Inventory::take(const SlotRef &from, const SlotRef &to, int count) {
    const auto source = item(from);
    const auto destination = item(to);
    if (from == to || source.isAir() || !destination.isAir() || !containerId(from) || !containerId(to)) {
        return false;
    }
    const int amount = count <= 0 || count > source.mCount ? source.mCount : count;
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Take;
    action.mCount = amount;
    action.mSource = transferData(from);
    action.mDestination = transferData(to);
    auto moved = source;
    moved.mCount = amount;
    auto remaining = source;
    remaining.mCount -= amount;
    return commit(std::move(action), {{to, moved}, {from, remaining.mCount > 0 ? remaining : ItemStack::air()}});
}

bool Inventory::exchange(const SlotRef &first, const SlotRef &second, SlotNaming naming) {
    const auto left = item(first);
    const auto right = item(second);
    if (first == second || (left.isAir() && right.isAir()) || !containerId(first) || !containerId(second)) {
        return false;
    }
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Swap;
    action.mSource = naming == SlotNaming::Combined ? transferData(first) : slotData(first);
    action.mDestination = naming == SlotNaming::Combined ? transferData(second) : slotData(second);
    return commit(std::move(action), {{first, right}, {second, left}});
}

bool Inventory::moveToHotbar(int from, int hotbarSlot) {
    const SlotRef source{ContainerKind::Inventory, from};
    const SlotRef destination{ContainerKind::Inventory, hotbarSlot};
    if (hotbarSlot < 0 || hotbarSlot >= kHotbarSize) {
        return false;
    }
    return item(destination).isAir() ? take(source, destination, 0) : exchange(source, destination);
}

std::optional<int> Inventory::findSlot(int first, int last, const std::function<bool(const ItemStack &)> &predicate) const {
    for (int slot = std::max(first, 0); slot < std::min(last, kInventorySize); ++slot) {
        const auto &stack = inventory_[slot];
        if (!stack.isAir() && stack.mCount > 0 && predicate(stack)) {
            return slot;
        }
    }
    return std::nullopt;
}

std::optional<int> Inventory::emptyHotbarSlot() const {
    for (int slot = 0; slot < kHotbarSize; ++slot) {
        if (inventory_[slot].isAir() || inventory_[slot].mCount == 0) {
            return slot;
        }
    }
    return std::nullopt;
}

std::optional<int32_t> Inventory::place(const SlotRef &from, const SlotRef &to) {
    const auto source = item(from);
    if (from == to || source.isAir() || source.mCount <= 0 || !item(to).isAir() || !containerId(from) ||
        !containerId(to)) {
        return std::nullopt;
    }
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Place;
    action.mCount = std::min(source.mCount, kMaximumStackCount);
    action.mSource = transferData(from);
    action.mDestination = transferData(to);
    auto moved = source;
    moved.mCount = action.mCount;
    auto remaining = source;
    remaining.mCount -= action.mCount;
    if (!commit(std::move(action), {{to, moved}, {from, remaining.mCount > 0 ? remaining : ItemStack::air()}})) {
        return std::nullopt;
    }
    return nextRequestId_;
}

std::optional<int32_t> Inventory::takeToCursor(const SlotRef &from, int count) {
    const auto &source = item(from);
    if (source.isAir() || !containerId(from)) {
        return std::nullopt;
    }
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Take;
    action.mCount = count;
    action.mSource = transferData(from);
    action.mDestination.mContainer = ContainerSlotType::Cursor;
    action.mDestination.mContainerName.mContainer = ContainerSlotType::Cursor;
    action.mDestination.mSlot = 0;
    action.mDestination.mStackNetworkId = 0;
    const int taken = std::min(count, source.mCount);
    auto moved = source;
    moved.mCount = taken;
    auto remaining = source;
    remaining.mCount -= taken;
    const SlotRef cursor{ContainerKind::Cursor, 0};
    if (!commit(std::move(action), {{cursor, moved}, {from, remaining.mCount > 0 ? remaining : ItemStack::air()}})) {
        return std::nullopt;
    }
    return nextRequestId_;
}

RequestStatus Inventory::requestStatus(int32_t requestId) {
    if (pending_.count(requestId) != 0) {
        return RequestStatus::Pending;
    }
    const auto found = results_.find(requestId);
    if (found == results_.end()) {
        return RequestStatus::Rejected;
    }
    return found->second ? RequestStatus::Accepted : RequestStatus::Rejected;
}

void Inventory::forgetRequest(int32_t requestId) {
    if (const auto found = pending_.find(requestId); found != pending_.end()) {
        restore(found->second);
        pending_.erase(found);
    }
    results_.erase(requestId);
}

std::optional<OpenContainer> Inventory::closeOpenContainer() {
    if (!open_ || open_->windowId == kInventoryWindow) {
        return std::nullopt;
    }
    auto closed = std::move(open_);
    open_.reset();
    return closed;
}

void Inventory::assume(const SlotRef &slot, const ItemStack &stack) {
    if (auto *target = mutableItem(slot)) {
        *target = stack;
        syncToPlayer(slot);
    }
}

bool Inventory::legacyExchange(const SlotRef &first, const SlotRef &second) {
    const auto firstWindow = containerId(first);
    const auto secondWindow = containerId(second);
    if (first == second || !firstWindow || !secondWindow) {
        return false;
    }
    const auto left = item(first);
    const auto right = item(second);
    InventoryTransactionPacket transaction;
    transaction.mTransactionType = InventoryTransactionType::Normal;
    const auto action = [](int window, int slot, const ItemStack &from, const ItemStack &to) {
        InventoryActionData data;
        data.mSource.mType = InventorySourceType::Container;
        data.mSource.mContainerId = window;
        data.mSlot = slot;
        data.mFromItem = from;
        data.mToItem = to;
        return data;
    };
    transaction.mActions.push_back(action(*firstWindow, first.slot, left, right));
    transaction.mActions.push_back(action(*secondWindow, second.slot, right, left));
    context_.sendToServer(transaction);
    *mutableItem(first) = right;
    *mutableItem(second) = left;
    syncToPlayer(first);
    syncToPlayer(second);
    return true;
}

bool Inventory::commit(ItemStackRequestAction action, const std::map<SlotRef, ItemStack> &after) {
    std::map<SlotRef, ItemStack> before;
    for (const auto &[slot, stack] : after) {
        before[slot] = item(slot);
    }
    if (!submit(std::move(action))) {
        return false;
    }
    auto &prediction = pending_[nextRequestId_];
    prediction.revert = std::move(before);
    for (const auto &[slot, stack] : after) {
        if (auto *target = mutableItem(slot)) {
            *target = stack;
        }
    }
    return true;
}

void Inventory::restore(const Prediction &prediction) {
    for (const auto &[slot, stack] : prediction.revert) {
        if (auto *target = mutableItem(slot)) {
            *target = stack;
        }
    }
}

ItemStackRequestSlotData Inventory::transferData(const SlotRef &slot) const {
    auto data = slotData(slot);
    if (slot.container == ContainerKind::Inventory) {
        data.mContainer = ContainerSlotType::HotbarAndInventory;
        data.mContainerName.mContainer = data.mContainer;
    } else if (slot.container == ContainerKind::Open) {
        data.mContainer = ContainerSlotType::LevelEntity;
        data.mContainerName.mContainer = data.mContainer;
    }
    return data;
}

bool Inventory::drop(const SlotRef &slot, int count) {
    const auto &stack = item(slot);
    if (stack.isAir() || !containerId(slot)) {
        return false;
    }
    ItemStackRequestAction action;
    action.mType = ItemStackRequestActionType::Drop;
    action.mCount = count <= 0 || count > stack.mCount ? stack.mCount : count;
    action.mSource = slotData(slot);
    action.mRandomly = false;
    return submit(std::move(action));
}

bool Inventory::hold(const std::string &identifier) {
    const auto found = find(identifier);
    if (!found) {
        return false;
    }
    if (found->slot < kHotbarSize) {
        return select(found->slot);
    }
    const auto empty = std::find_if(inventory_.begin(), inventory_.begin() + kHotbarSize, [](const ItemStack &stack) {
        return stack.isAir();
    });
    const int target = empty != inventory_.begin() + kHotbarSize
                           ? static_cast<int>(std::distance(inventory_.begin(), empty))
                           : selected_;
    if (!swap(*found, {ContainerKind::Inventory, target})) {
        return false;
    }
    return select(target);
}

void Inventory::reset() {
    inventory_.fill(ItemStack::air());
    armor_.fill(ItemStack::air());
    offhand_ = ItemStack::air();
    cursor_ = ItemStack::air();
    selected_ = 0;
    open_.reset();
    pending_.clear();
}

void Inventory::inventoryContent(const InventoryContentPacket &packet) {
    if (open_ && packet.mContainerId == open_->windowId) {
        open_->slots.clear();
    }
    for (size_t index = 0; index < packet.mContents.size(); ++index) {
        if (const auto slot = resolveWindow(packet.mContainerId, static_cast<int>(index))) {
            if (auto *target = mutableItem(*slot)) {
                *target = packet.mContents[index];
            }
        }
    }
}

void Inventory::inventorySlot(const InventorySlotPacket &packet) {
    if (const auto slot = resolveWindow(packet.mContainerId, packet.mSlot)) {
        if (auto *target = mutableItem(*slot)) {
            *target = packet.mItem;
        }
    }
}

void Inventory::containerOpen(const ContainerOpenPacket &packet) {
    if (packet.mType == ContainerType::Inventory || packet.mWindowId == kInventoryWindow) {
        return;
    }
    OpenContainer container;
    container.windowId = packet.mWindowId;
    container.type = packet.mType;
    container.position = packet.mBlockPosition;
    container.uniqueActorId = packet.mUniqueActorId;
    open_ = std::move(container);
}

void Inventory::containerClose(const ContainerClosePacket &packet) {
    if (open_ && open_->windowId == packet.mWindowId) {
        open_.reset();
    }
}

void Inventory::playerHotbar(const PlayerHotbarPacket &packet) {
    if (packet.mSelectHotbarSlot && packet.mContainerId == kInventoryWindow && packet.mSelectedHotbarSlot >= 0 &&
        packet.mSelectedHotbarSlot < kHotbarSize) {
        selected_ = packet.mSelectedHotbarSlot;
    }
}

void Inventory::mobEquipment(PacketDirection direction, const MobEquipmentPacket &packet) {
    if (packet.mContainerId != kInventoryWindow || packet.mHotbarSlot < 0 || packet.mHotbarSlot >= kHotbarSize) {
        return;
    }
    if (direction == PacketDirection::ServerToClient &&
        static_cast<uint64_t>(packet.mRuntimeActorId) != context_.world().player().runtimeId) {
        return;
    }
    selected_ = packet.mHotbarSlot;
}

void Inventory::itemStackRequest(const ItemStackRequestPacket &packet) {
    for (const auto &request : packet.mRequests) {
        track(request);
    }
}

void Inventory::authInput(const PlayerAuthInputPacket &packet) {
    if (packet.mHasItemStackRequest) {
        track(packet.mItemStackRequest);
    }
}

void Inventory::track(const ItemStackRequest &request) {
    auto prediction = predict(request);
    prediction.sent = std::chrono::steady_clock::now();
    pending_[request.mRequestId] = std::move(prediction);
}

InventoryVerdict Inventory::itemStackResponse(ItemStackResponsePacket &packet) {
    bool removed = false;
    auto entry = packet.mEntries.begin();
    while (entry != packet.mEntries.end()) {
        const auto found = pending_.find(entry->mRequestId);
        if (found == pending_.end()) {
            ++entry;
            continue;
        }
        const bool own = found->second.own;
        if (own) {
            results_[entry->mRequestId] = entry->mResult == kResponseOk;
            while (results_.size() > kMaximumResults) {
                results_.erase(results_.begin());
            }
        }
        if (entry->mResult == kResponseOk) {
            applyResponse(*entry, found->second);
        } else if (own) {
            restore(found->second);
            for (const auto &[slot, stack] : found->second.items) {
                syncToPlayer(slot);
            }
        }
        pending_.erase(found);
        if (own) {
            entry = packet.mEntries.erase(entry);
            removed = true;
        } else {
            ++entry;
        }
    }
    if (!removed) {
        return InventoryVerdict::Forward;
    }
    return packet.mEntries.empty() ? InventoryVerdict::Consumed : InventoryVerdict::Rewritten;
}

void Inventory::applyResponse(const ItemStackResponseEntry &entry, const Prediction &prediction) {
    for (const auto &container : entry.mContainers) {
        for (const auto &slotInfo : container.mItems) {
            const auto slot = resolve(container.mContainerName.mContainer, slotInfo.mSlot);
            if (!slot) {
                continue;
            }
            auto *target = mutableItem(*slot);
            if (target == nullptr) {
                continue;
            }
            if (slotInfo.mCount <= 0) {
                *target = ItemStack::air();
            } else {
                const auto expected = prediction.items.find(*slot);
                if (expected != prediction.items.end() && !expected->second.isAir()) {
                    *target = expected->second;
                }
                target->mCount = slotInfo.mCount;
                target->mUsingNetId = true;
                target->mNetId = slotInfo.mStackNetworkId;
            }
            if (prediction.own) {
                syncToPlayer(*slot);
            }
        }
    }
}

Inventory::Prediction Inventory::predict(const ItemStackRequest &request) {
    Prediction prediction;
    std::vector<ItemStack> created;
    for (const auto &action : request.mActions) {
        if (action.mType == ItemStackRequestActionType::CraftResultsDeprecated) {
            created.insert(created.end(), action.mResultItems.begin(), action.mResultItems.end());
        }
    }
    for (const auto &action : request.mActions) {
        switch (action.mType) {
        case ItemStackRequestActionType::Take:
        case ItemStackRequestActionType::Place: {
            auto source = predicted(prediction, action.mSource, created);
            auto destination = predicted(prediction, action.mDestination, created);
            if (source.isAir()) {
                break;
            }
            const int moved = std::min(action.mCount, source.mCount);
            if (destination.isAir()) {
                destination = source;
                destination.mCount = moved;
            } else {
                destination.mCount += moved;
            }
            source.mCount -= moved;
            store(prediction, action.mDestination, std::move(destination));
            store(prediction, action.mSource, source.mCount > 0 ? std::move(source) : ItemStack::air());
            break;
        }
        case ItemStackRequestActionType::Swap: {
            auto source = predicted(prediction, action.mSource, created);
            auto destination = predicted(prediction, action.mDestination, created);
            store(prediction, action.mSource, std::move(destination));
            store(prediction, action.mDestination, std::move(source));
            break;
        }
        case ItemStackRequestActionType::Drop:
        case ItemStackRequestActionType::Destroy:
        case ItemStackRequestActionType::Consume: {
            auto source = predicted(prediction, action.mSource, created);
            source.mCount -= action.mCount;
            store(prediction, action.mSource, source.mCount > 0 ? std::move(source) : ItemStack::air());
            break;
        }
        default:
            break;
        }
    }
    return prediction;
}

ItemStack Inventory::predicted(const Prediction &prediction, const ItemStackRequestSlotData &data,
                               const std::vector<ItemStack> &created) {
    if (data.mContainer == ContainerSlotType::CreatedOutput) {
        return created.empty() ? ItemStack::air() : created.front();
    }
    const auto slot = resolve(data.mContainer, data.mSlot);
    if (!slot) {
        return ItemStack::air();
    }
    const auto found = prediction.items.find(*slot);
    return found != prediction.items.end() ? found->second : item(*slot);
}

void Inventory::store(Prediction &prediction, const ItemStackRequestSlotData &data, ItemStack stack) {
    if (data.mContainer == ContainerSlotType::CreatedOutput) {
        return;
    }
    if (const auto slot = resolve(data.mContainer, data.mSlot)) {
        prediction.items[*slot] = std::move(stack);
    }
}

bool Inventory::submit(ItemStackRequestAction action) {
    ItemStackRequest request;
    nextRequestId_ = nextRequestId_ >= -1 || nextRequestId_ <= kLastRequestId ? kFirstRequestId
                                                                             : nextRequestId_ - kRequestIdStep;
    request.mRequestId = nextRequestId_;
    request.mActions.push_back(std::move(action));
    auto prediction = predict(request);
    prediction.own = true;
    prediction.sent = std::chrono::steady_clock::now();
    pending_[request.mRequestId] = std::move(prediction);
    ItemStackRequestPacket packet;
    packet.mRequests.push_back(std::move(request));
    context_.sendToServer(packet);
    return true;
}

std::optional<SlotRef> Inventory::resolve(ContainerSlotType type, int slot) {
    switch (type) {
    case ContainerSlotType::Unknown:
    case ContainerSlotType::CreatedOutput:
        return std::nullopt;
    case ContainerSlotType::Hotbar:
    case ContainerSlotType::Inventory:
    case ContainerSlotType::HotbarAndInventory:
        return SlotRef{ContainerKind::Inventory, slot};
    case ContainerSlotType::Armor:
        return SlotRef{ContainerKind::Armor, slot};
    case ContainerSlotType::Offhand:
        return SlotRef{ContainerKind::Offhand, 0};
    case ContainerSlotType::Cursor:
        return SlotRef{ContainerKind::Cursor, 0};
    default:
        if (!open_) {
            return std::nullopt;
        }
        if (open_->type != ContainerType::Furnace && open_->type != ContainerType::BlastFurnace) {
            open_->slotType = type;
        }
        return SlotRef{ContainerKind::Open, slot};
    }
}

std::optional<SlotRef> Inventory::resolveWindow(int containerId, int slot) const {
    switch (containerId) {
    case kInventoryWindow:
        return SlotRef{ContainerKind::Inventory, slot};
    case kOffhandWindow:
        return SlotRef{ContainerKind::Offhand, 0};
    case kArmorWindow:
        return SlotRef{ContainerKind::Armor, slot};
    case kUiWindow:
        return slot == 0 ? std::optional<SlotRef>(SlotRef{ContainerKind::Cursor, 0}) : std::nullopt;
    default:
        if (open_ && open_->windowId == containerId) {
            return SlotRef{ContainerKind::Open, slot};
        }
        return std::nullopt;
    }
}

ItemStack *Inventory::mutableItem(const SlotRef &slot) {
    switch (slot.container) {
    case ContainerKind::Inventory:
        return slot.slot >= 0 && slot.slot < kInventorySize ? &inventory_[slot.slot] : nullptr;
    case ContainerKind::Armor:
        return slot.slot >= 0 && slot.slot < kArmorSize ? &armor_[slot.slot] : nullptr;
    case ContainerKind::Offhand:
        return &offhand_;
    case ContainerKind::Cursor:
        return &cursor_;
    case ContainerKind::Open:
        return open_ && slot.slot >= 0 ? &open_->slots[slot.slot] : nullptr;
    }
    return nullptr;
}

ItemStackRequestSlotData Inventory::slotData(const SlotRef &slot) const {
    ItemStackRequestSlotData data;
    data.mSlot = slot.slot;
    switch (slot.container) {
    case ContainerKind::Inventory:
        data.mContainer = slot.slot < kHotbarSize ? ContainerSlotType::Hotbar : ContainerSlotType::Inventory;
        break;
    case ContainerKind::Armor:
        data.mContainer = ContainerSlotType::Armor;
        break;
    case ContainerKind::Offhand:
        data.mContainer = ContainerSlotType::Offhand;
        data.mSlot = 1;
        break;
    case ContainerKind::Cursor:
        data.mContainer = ContainerSlotType::Cursor;
        data.mSlot = 0;
        break;
    case ContainerKind::Open:
        data.mContainer = open_ ? open_->slotType : ContainerSlotType::LevelEntity;
        if (open_ && (open_->type == ContainerType::Furnace || open_->type == ContainerType::BlastFurnace)) {
            data.mContainer = slot.slot == 0   ? (open_->type == ContainerType::Furnace
                                                      ? ContainerSlotType::FurnaceIngredient
                                                      : ContainerSlotType::BlastFurnaceIngredient)
                              : slot.slot == 1 ? ContainerSlotType::FurnaceFuel
                                               : ContainerSlotType::FurnaceResult;
        }
        break;
    }
    const auto &stack = item(slot);
    data.mStackNetworkId = stack.isAir() ? 0 : stack.mNetId;
    data.mContainerName.mContainer = data.mContainer;
    return data;
}

std::optional<int> Inventory::containerId(const SlotRef &slot) const {
    switch (slot.container) {
    case ContainerKind::Inventory:
        return slot.slot >= 0 && slot.slot < kInventorySize ? std::optional<int>(kInventoryWindow) : std::nullopt;
    case ContainerKind::Armor:
        return slot.slot >= 0 && slot.slot < kArmorSize ? std::optional<int>(kArmorWindow) : std::nullopt;
    case ContainerKind::Offhand:
        return kOffhandWindow;
    case ContainerKind::Cursor:
        return kUiWindow;
    case ContainerKind::Open:
        return open_ && slot.slot >= 0 ? std::optional<int>(open_->windowId) : std::nullopt;
    }
    return std::nullopt;
}

void Inventory::syncToPlayer(const SlotRef &slot) {
    const auto window = containerId(slot);
    if (!window) {
        return;
    }
    InventorySlotPacket packet;
    packet.mContainerId = *window;
    packet.mSlot = slot.container == ContainerKind::Offhand || slot.container == ContainerKind::Cursor ? 0 : slot.slot;
    packet.mItem = item(slot);
    context_.sendToPlayer(packet);
}

}
