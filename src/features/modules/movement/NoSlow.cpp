#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <limits>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr float kDefaultMovement = 0.1f;
constexpr float kUseModifier = 0.1225f;
const std::string kMovementAttribute = "minecraft:movement";
const std::string kBow = "minecraft:bow";

class NoSlow final : public Module {
public:
    NoSlow()
        : Module({"no_slow", "NoSlow", ModuleCategory::Movement,
                  "Keep moving while eating, drinking, or drawing a bow"}) {
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemRelease) {
                release(event.context());
            } else if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                       packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir)) {
                hold(event.context());
            }
        });
        onClientPacket<MobEquipmentPacket>([this](MobEquipmentPacket &, PacketEvent &event) {
            release(event.context());
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &, PacketEvent &event) {
            sync(event.context(), true);
        });
        onServerPacket<UpdateAttributesPacket>([this](UpdateAttributesPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (packet.mRuntimeActorId != static_cast<int64_t>(context.world().player().runtimeId)) {
                return;
            }
            bool found = false;
            for (auto &attribute : packet.mAttributes) {
                if (attribute.mName == kMovementAttribute) {
                    attribute.mValue = clientSpeed(context, true, attribute.mValue);
                    sent_ = attribute.mValue;
                    found = true;
                }
            }
            if (found) {
                event.markModified();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        sync(context, true);
    }

    void onDisable(ModuleContext &context) override {
        sync(context, false);
        holding_ = false;
    }

private:
    void hold(ModuleContext &context) {
        if (holding_) {
            return;
        }
        holding_ = true;
        sync(context, true);
    }

    void release(ModuleContext &context) {
        if (!holding_) {
            return;
        }
        holding_ = false;
        sync(context, true);
    }

    float clientSpeed(ModuleContext &context, bool enabled, float base) const {
        if (!enabled || !holding_) {
            return base;
        }
        const auto held = itemIdentifier(context.inventory().heldItem());
        if (!consumableItem(held) && held != kBow) {
            return base;
        }
        return base / kUseModifier;
    }

    void sync(ModuleContext &context, bool enabled) {
        const auto &player = context.world().player();
        const auto found = player.attributes.find(kMovementAttribute);
        const float base = found == player.attributes.end() ? 0.0f : found->second;
        const float value = clientSpeed(context, enabled, base);
        if (value == sent_) {
            return;
        }
        sent_ = value;
        AttributeData attribute;
        attribute.mName = kMovementAttribute;
        attribute.mValue = value;
        attribute.mMinimum = 0.0f;
        attribute.mMaximum = std::numeric_limits<float>::max();
        attribute.mDefaultMinimum = 0.0f;
        attribute.mDefaultMaximum = std::numeric_limits<float>::max();
        attribute.mDefaultValue = kDefaultMovement;
        UpdateAttributesPacket packet;
        packet.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
        packet.mAttributes.push_back(attribute);
        context.sendToPlayer(packet);
    }

    bool holding_ = false;
    float sent_ = 0.0f;
};

SOLAR_MODULE(NoSlow);

}
}
