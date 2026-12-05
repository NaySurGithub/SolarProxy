#include "solar/game/world/Entity.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AddItemActorPacket.h"
#include "Protocol/Packets/MobArmorEquipmentPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace solar {
namespace {

const std::string kIdentifier = "solar:item_physics";
constexpr uint64_t kIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 44);
constexpr int32_t kOffhandContainer = 119;

enum class Slot { MainHand, OffHand, Head, Chest, Legs, Feet };

Slot slotFor(const std::string &identifier) {
    static const std::vector<std::pair<const char *, Slot>> rules = {
        {"minecraft:carved_pumpkin", Slot::Head}, {"_head", Slot::Head},       {"_skull", Slot::Head},
        {"helmet", Slot::Head},                   {"shield", Slot::OffHand},   {"elytra", Slot::Chest},
        {"chestplate", Slot::Chest},              {"leggings", Slot::Legs},    {"boots", Slot::Feet}};
    for (const auto &[key, slot] : rules) {
        if (identifier.find(key) != std::string::npos) return slot;
    }
    return Slot::MainHand;
}

constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;

EntityDataEntry floatEntry(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

class ItemPhysics final : public Module {
public:
    ItemPhysics()
        : Module({"item_physics", "ItemPhysics", ModuleCategory::Visual, "Dropped items lie flat on the ground.",
                  false, {"iphysics"}}) {
        onServerPacket<AddItemActorPacket>([this](AddItemActorPacket &packet, PacketEvent &event) {
            Item item{kIdBase | ++serial_, packet, packet.mPosition};
            spawn(event.context(), item);
            items_[packet.mRuntimeActorId] = std::move(item);
            event.cancel();
        });
    }

    void onDisable(ModuleContext &context) override {
        for (auto &[runtimeId, item] : items_) {
            remove(context, item.id);
            if (context.world().entity(runtimeId) != nullptr) {
                item.original.mPosition = item.at;
                context.sendToPlayer(item.original);
            }
        }
        items_.clear();
    }

    void onTick(ModuleContext &context) override {
        for (auto it = items_.begin(); it != items_.end();) {
            const auto *entity = context.world().entity(it->first);
            if (entity == nullptr) {
                remove(context, it->second.id);
                it = items_.erase(it);
                continue;
            }
            const auto &position = entity->position;
            if (position.x != it->second.at.x || position.y != it->second.at.y || position.z != it->second.at.z) {
                it->second.at = position;
                MoveActorAbsolutePacket move;
                move.mRuntimeActorId = static_cast<int64_t>(it->second.id);
                move.mPosition = position;
                move.mOnGround = entity->onGround;
                context.sendToPlayer(move);
            }
            ++it;
        }
    }

private:
    struct Item {
        uint64_t id = 0;
        AddItemActorPacket original;
        Vector3f at;
    };

    static void spawn(ModuleContext &context, const Item &item) {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(item.id);
        actor.mRuntimeActorId = static_cast<int64_t>(item.id);
        actor.mIdentifier = kIdentifier;
        actor.mPosition = item.at;
        EntityDataEntry flags;
        flags.mId = kEntityFlagsKey;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        actor.mMetadata.mEntries = {flags, floatEntry(kEntityWidthKey, 0.0f), floatEntry(kEntityHeightKey, 0.0f)};
        context.sendToPlayer(actor);
        const auto &stack = item.original.mItemInHand;
        const Slot slot = slotFor(itemIdentifier(stack));
        if (slot == Slot::MainHand || slot == Slot::OffHand) {
            MobEquipmentPacket hand;
            hand.mRuntimeActorId = static_cast<int64_t>(item.id);
            hand.mItem = stack;
            if (slot == Slot::OffHand) {
                hand.mContainerId = kOffhandContainer;
                hand.mInventorySlot = 1;
            }
            context.sendToPlayer(hand);
            return;
        }
        MobArmorEquipmentPacket armor;
        armor.mRuntimeActorId = static_cast<int64_t>(item.id);
        (slot == Slot::Head ? armor.mHelmet : slot == Slot::Chest ? armor.mChestplate
                                             : slot == Slot::Legs ? armor.mLeggings : armor.mBoots) = stack;
        context.sendToPlayer(armor);
    }

    static void remove(ModuleContext &context, uint64_t id) {
        RemoveActorPacket remove;
        remove.mUniqueActorId = static_cast<int64_t>(id);
        context.sendToPlayer(remove);
    }

    std::unordered_map<uint64_t, Item> items_;
    uint64_t serial_ = 0;
};

SOLAR_MODULE(ItemPhysics);

}
}
