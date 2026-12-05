#include "solar/game/world/Explosion.h"

#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/world/BlockWorld.h"

#include <array>
#include <cmath>
#include <limits>

namespace solar {

bool explosionPathClear(ModuleContext &context, const CombatVec &from, const CombatVec &to,
                        const std::optional<BlockPos> &ignored) {
    const auto delta = to - from;
    std::array<int, 3> cell{};
    std::array<int, 3> end{};
    std::array<int, 3> step{};
    std::array<double, 3> crossing{};
    std::array<double, 3> stride{};
    for (int axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(from[axis]) || !std::isfinite(to[axis]) || std::abs(from[axis]) > 30000000.0 ||
            std::abs(to[axis]) > 30000000.0) {
            return false;
        }
        cell[axis] = static_cast<int>(std::floor(from[axis]));
        end[axis] = static_cast<int>(std::floor(to[axis]));
        step[axis] = delta[axis] > 0.0 ? 1 : -1;
        stride[axis] = delta[axis] == 0.0 ? std::numeric_limits<double>::infinity() : std::abs(1.0 / delta[axis]);
        crossing[axis] = delta[axis] == 0.0 ? std::numeric_limits<double>::infinity()
                                            : (cell[axis] + (step[axis] > 0 ? 1.0 : 0.0) - from[axis]) / delta[axis];
    }
    const NavigationWorld terrain(context.blocks());
    for (int visited = 0; visited < 256; ++visited) {
        const BlockPos block{cell[0], cell[1], cell[2]};
        if (!context.blocks().blockAt(block.x, block.y, block.z).found()) {
            return false;
        }
        for (int below = 0; below <= 1; ++below) {
            const BlockPos owner{block.x, block.y - below, block.z};
            if ((ignored && owner == *ignored) || !context.blocks().blockAt(owner.x, owner.y, owner.z).found()) {
                continue;
            }
            for (const auto &box : terrain.boxes(owner)) {
                constexpr double epsilon = 1.0e-6;
                const auto hit = rayHitsBox(from, delta, {box.minX + epsilon, box.minY + epsilon, box.minZ + epsilon},
                                            {box.maxX - epsilon, box.maxY - epsilon, box.maxZ - epsilon}, 1.0);
                if (hit && hit->first < 1.0 - 1.0e-6) {
                    return false;
                }
            }
        }
        if (cell == end) {
            return true;
        }
        int axis = 0;
        if (crossing[1] < crossing[axis]) {
            axis = 1;
        }
        if (crossing[2] < crossing[axis]) {
            axis = 2;
        }
        if (crossing[axis] > 1.0) {
            return true;
        }
        cell[axis] += step[axis];
        crossing[axis] += stride[axis];
    }
    return false;
}

double explosionExposure(ModuleContext &context, const CombatVec &explosion, const ExplosionBox &box,
                         const std::optional<BlockPos> &ignored) {
    const double dx = 1.0 / ((box.max.x - box.min.x) * 2.0 + 1.0);
    const double dy = 1.0 / ((box.max.y - box.min.y) * 2.0 + 1.0);
    const double dz = 1.0 / ((box.max.z - box.min.z) * 2.0 + 1.0);
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) || dx <= 0 || dy <= 0 || dz <= 0 ||
        box.max.x < box.min.x || box.max.y < box.min.y || box.max.z < box.min.z) {
        return 0.0;
    }
    const double offsetX = (1.0 - std::floor(1.0 / dx) * dx) / 2.0;
    const double offsetZ = (1.0 - std::floor(1.0 / dz) * dz) / 2.0;
    double hits = 0.0;
    double total = 0.0;
    for (double x = 0.0; x <= 1.0; x += dx) {
        for (double y = 0.0; y <= 1.0; y += dy) {
            for (double z = 0.0; z <= 1.0; z += dz) {
                const CombatVec point{box.min.x + (box.max.x - box.min.x) * x + offsetX,
                                      box.min.y + (box.max.y - box.min.y) * y,
                                      box.min.z + (box.max.z - box.min.z) * z + offsetZ};
                ++total;
                const CombatVec delta = point - explosion;
                if (delta.dot(delta) == 0.0 || explosionPathClear(context, explosion, point, ignored)) {
                    ++hits;
                }
            }
        }
    }
    return total == 0.0 ? 0.0 : hits / total;
}

double explosionDamage(ModuleContext &context, const CombatVec &explosion, const CombatVec &centre,
                       const ExplosionBox &box, double blastRadius, const std::optional<BlockPos> &ignored) {
    if (!std::isfinite(blastRadius) || blastRadius <= 0.0) {
        return 0.0;
    }
    const CombatVec delta = centre - explosion;
    const double distance = std::sqrt(delta.dot(delta));
    if (!std::isfinite(distance) || distance > blastRadius) {
        return 0.0;
    }
    const double exposure = explosionExposure(context, explosion, box, ignored);
    if (exposure <= 0.0) {
        return 0.0;
    }
    const double impact = (1.0 - distance / blastRadius) * exposure;
    if (impact <= 0.0) {
        return 0.0;
    }
    return std::floor((impact * impact + impact) * blastRadius * 3.5 + 1.0);
}

}
