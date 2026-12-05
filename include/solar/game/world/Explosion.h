#pragma once

#include "solar/game/pathfinding/NavigationTypes.h"
#include "solar/game/world/Combat.h"

namespace solar {

struct ExplosionBox {
    CombatVec min;
    CombatVec max;
};

bool explosionPathClear(ModuleContext &context, const CombatVec &from, const CombatVec &to,
                        const std::optional<BlockPos> &ignored = std::nullopt);
double explosionExposure(ModuleContext &context, const CombatVec &explosion, const ExplosionBox &box,
                         const std::optional<BlockPos> &ignored = std::nullopt);
double explosionDamage(ModuleContext &context, const CombatVec &explosion, const CombatVec &centre,
                       const ExplosionBox &box, double blastRadius,
                       const std::optional<BlockPos> &ignored = std::nullopt);

}
