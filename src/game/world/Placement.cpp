#include "solar/game/world/Placement.h"

#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"

#include <array>
#include <chrono>
#include <cmath>
#include <limits>

namespace solar {
namespace {

constexpr std::array<std::array<int, 2>, 8> kPlacementOffsets = {
    {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};

bool isAir(const std::string &name) {
    return name.empty() || name == "minecraft:air";
}

bool isLiquid(const std::string &name) {
    return name == "minecraft:water" || name == "minecraft:flowing_water" || name == "minecraft:lava" ||
           name == "minecraft:flowing_lava";
}

}

std::optional<BlockPos> placementBeside(ModuleContext &context, const Entity &target,
                                        const std::function<bool(const BlockPos &)> &accept) {
    const auto targetFeet = toCombatVec(target.feetPosition());
    const int targetX = static_cast<int>(std::floor(targetFeet.x));
    const int targetY = static_cast<int>(std::floor(targetFeet.y));
    const int targetZ = static_cast<int>(std::floor(targetFeet.z));
    const auto &blocks = context.blocks();
    const auto range = blocks.heightRange(context.world().player().dimensionId);
    std::optional<BlockPos> best;
    double bestDistance = std::numeric_limits<double>::max();
    for (const int level : {targetY, targetY - 1}) {
        if (level < range.minimumY() || level > range.maximumY()) {
            continue;
        }
        for (const auto &offset : kPlacementOffsets) {
            const BlockPos spot{targetX + offset[0], level, targetZ + offset[1]};
            const auto block = blocks.blockAt(spot.x, spot.y, spot.z);
            if (!block.found() || !isAir(block.state->name)) {
                continue;
            }
            const auto support = blocks.blockAt(spot.x, spot.y - 1, spot.z);
            if (!support.found() || isAir(support.state->name) || isLiquid(support.state->name)) {
                continue;
            }
            if (blockOccupied(context, spot.x, spot.y, spot.z)) {
                continue;
            }
            if (accept && !accept(spot)) {
                continue;
            }
            const CombatVec delta = targetFeet - CombatVec{spot.x + 0.5, spot.y + 0.5, spot.z + 0.5};
            const double distance = delta.dot(delta);
            if (!best || distance < bestDistance) {
                best = spot;
                bestDistance = distance;
            }
        }
    }
    return best;
}

bool clickBlockWith(ModuleContext &context, int slot, const BlockPos &block, int face, const Vector3f &clicked) {
    const auto lookup = context.blocks().blockAt(block.x, block.y, block.z);
    if (!lookup.found()) {
        return false;
    }
    auto &inventory = context.inventory();
    const int current = inventory.selectedSlot();
    const auto item = inventory.item({ContainerKind::Inventory, slot});
    BlockSupport support;
    support.position = block;
    support.face = face;
    support.clicked = clicked;
    support.state = lookup.state;
    support.networkId = lookup.networkId;
    if (slot != current) {
        inventory.equip(slot, false);
    }
    context.sendToServer(placeTransaction(support, slot, item, context.world().player().position));
    if (slot != current) {
        inventory.equip(current, false);
    }
    context.automation().lastPlace = std::chrono::steady_clock::now();
    return true;
}

std::optional<int> usableItemSlot(ModuleContext &context, const std::string &identifier, bool fromInventory) {
    auto &inventory = context.inventory();
    const auto matches = [&identifier](const ItemStack &item) {
        return itemIdentifier(item) == identifier;
    };
    if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, matches)) {
        return slot;
    }
    if (!fromInventory) {
        return std::nullopt;
    }
    const auto from = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, matches);
    const auto to = inventory.emptyHotbarSlot();
    if (!from || !to) {
        return std::nullopt;
    }
    inventory.moveToHotbar(*from, *to);
    return to;
}

}
