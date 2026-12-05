#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <cmath>
#include <optional>
#include <vector>

namespace solar {
namespace {

constexpr int kFaceCount = 6;

class Scaffold final : public Module {
public:
    Scaffold()
        : Module({"scaffold", "Scaffold", ModuleCategory::World, "Places blocks under you while you walk."}),
          blockOnly_(toggle("block_only", "Block Only", false)) {
        setForm(chat::gray() + "Scaffold automatically places blocks under you while walking.", true);
        blockOnly_.setHint("Only places when holding a block in hand");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            apply(event.context(), packet);
        });
    }

private:
    static bool placeAround(ModuleContext &context, const BlockPos &target, int slot, const ItemStack &item) {
        std::vector<BlockPos> candidates;
        candidates.reserve(36);
        for (int face = 0; face < kFaceCount; ++face) {
            candidates.push_back(faceOffset(target, face));
        }
        for (int first = 0; first < kFaceCount; ++first) {
            const auto neighbour = faceOffset(target, first);
            for (int second = 0; second < kFaceCount; ++second) {
                if (second != oppositeFace(first)) {
                    candidates.push_back(faceOffset(neighbour, second));
                }
            }
        }
        for (const auto &candidate : candidates) {
            if (placeAgainstSupport(context, candidate, slot, item)) {
                return true;
            }
        }
        return false;
    }

    std::optional<int> blockSlot(ModuleContext &context) const {
        const auto &inventory = context.inventory();
        if (usableBlockItem(inventory.heldItem())) {
            return inventory.selectedSlot();
        }
        if (blockOnly_.value()) {
            return std::nullopt;
        }
        return inventory.findSlot(0, Inventory::kHotbarSize, usableBlockItem);
    }

    void apply(ModuleContext &context, const PlayerAuthInputPacket &input) {
        const BlockPos target{static_cast<int>(std::floor(input.mPosition.x)),
                              static_cast<int>(std::floor(input.mPosition.y - kPlayerEyeHeight)) - 1,
                              static_cast<int>(std::floor(input.mPosition.z))};
        if (!replaceableBlock(context.blocks(), target)) {
            return;
        }
        const auto slot = blockSlot(context);
        if (!slot) {
            return;
        }
        auto &inventory = context.inventory();
        const int original = inventory.selectedSlot();
        if (*slot != original) {
            inventory.equip(*slot, false);
        }
        const auto item = inventory.item({ContainerKind::Inventory, *slot});
        if (placeAgainstSupport(context, target, *slot, item) || placeAround(context, target, *slot, item)) {
            context.flushServer();
        }
        if (*slot != original) {
            inventory.equip(original, false);
        }
    }

    ToggleSetting &blockOnly_;
};

SOLAR_MODULE(Scaffold);

}
}
