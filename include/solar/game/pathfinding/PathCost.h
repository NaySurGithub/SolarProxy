#pragma once

#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/NavigationWorld.h"

#include <optional>

class ItemStack;

namespace solar {
class Inventory;
struct PlayerState;
class BlockWorld;

int enchantmentLevel(const ItemStack &item, int id);
int effectLevel(const PlayerState &player, int id);

class PathCost {
public:
    PathCost(const BlockWorld &blocks, const NavigationWorld &terrain, const Inventory &inventory,
             const PlayerState &player);
    MiningConditions conditions(const ItemStack &item, const MotionVector &feet, bool grounded) const;
    std::optional<PathAction> breaking(const BlockPos &block, const MotionVector &feet, bool grounded,
                                       MiningToolPolicy policy = MiningToolPolicy::Any) const;
    PathMaterial material(const std::vector<std::string> &allowed = {}) const;
    MotionInput equipment() const;

private:
    const BlockWorld &blocks_;
    const NavigationWorld &terrain_;
    const Inventory &inventory_;
    const PlayerState &player_;
};
}
