#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <optional>
#include <string>

namespace solar {
namespace {

constexpr int kEfficiency = 15;

MiningConditions conditionsFor(const ItemStack &item) {
    MiningConditions conditions;
    conditions.heldItem = itemIdentifier(item);
    if (toolKindOf(conditions.heldItem) != ToolKind::None) {
        conditions.efficiency = enchantmentLevel(item, kEfficiency);
    }
    return conditions;
}

class AutoToolSwap final : public Module {
public:
    AutoToolSwap()
        : Module({"auto_tool_swap", "AutoToolSwap", ModuleCategory::World,
                  "Switches to the fastest tool in your hotbar for the block you break.", false, {"ats"}}) {
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            for (const auto &action : packet.mPlayerActions) {
                if (action.mAction == PlayerActionType::StartBreak ||
                    action.mAction == PlayerActionType::BlockContinueDestroy ||
                    action.mAction == PlayerActionType::ContinueBreak) {
                    swapFor(event.context(), action.mBlockPosition);
                }
            }
        });
    }

private:
    static void swapFor(ModuleContext &context, const Vector3i &position) {
        const auto lookup = context.blocks().blockAt(position.x, position.y, position.z);
        if (!lookup.found() || lookup.state->name.empty() || lookup.state->name == "minecraft:air") {
            return;
        }
        auto &inventory = context.inventory();
        const auto best = bestSlot(inventory, lookup.state->name);
        if (best && *best != inventory.selectedSlot()) {
            inventory.equip(*best, true);
        }
    }

    static std::optional<int> bestSlot(const Inventory &inventory, const std::string &block) {
        float best = destroyProgressPerTick(block, conditionsFor(inventory.heldItem()));
        std::optional<int> found;
        bool sawTool = false;
        for (int slot = 0; slot < Inventory::kHotbarSize; ++slot) {
            const auto &item = inventory.item({ContainerKind::Inventory, slot});
            if (item.isAir() || item.mCount <= 0 || toolKindOf(itemIdentifier(item)) == ToolKind::None) {
                continue;
            }
            sawTool = true;
            const float progress = destroyProgressPerTick(block, conditionsFor(item));
            if (progress > 0.0f && progress > best) {
                best = progress;
                found = slot;
            }
        }
        if (found) {
            return found;
        }
        return sawTool ? std::optional<int>(inventory.selectedSlot()) : std::nullopt;
    }
};

SOLAR_MODULE(AutoToolSwap);

}
}
