#pragma once

#include "solar/game/world/Combat.h"

#include <optional>

namespace solar {

constexpr int kFullBowDraw = 20;

struct ArrowSolution {
    double angle = 0.0;
    int ticks = 0;
};

struct ProjectilePhysics {
    double speed = 0.0;
    double gravity = 0.05;
    double drag = 0.99;
};

double arrowSpeed(int drawTicks);
std::optional<ArrowSolution> solveArrow(ModuleContext &context, const CombatVec &eye, double yaw, double speed,
                                        double distance, double rise);
std::optional<ArrowSolution> solveProjectile(ModuleContext &context, const CombatVec &eye, double yaw,
                                             const ProjectilePhysics &physics, double distance, double rise);

}
