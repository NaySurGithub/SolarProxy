#include "solar/game/world/Ballistics.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>

namespace solar {
namespace {

constexpr double kArrowGravity = 0.05;
constexpr double kArrowDrag = 0.99;
constexpr double kMaxSpeed = 3.0;
constexpr int kFlightCap = 200;
constexpr int kSolveSteps = 20;
constexpr int kArcSamples = 4;
constexpr double kPi = 3.14159265358979323846;

struct Flight {
    double height = 0.0;
    int ticks = 0;
};

std::optional<Flight> simulate(const ProjectilePhysics &physics, double angle, double distance) {
    double horizontal = physics.speed * std::cos(angle);
    double vertical = physics.speed * std::sin(angle);
    if (horizontal <= 0.0001) {
        return std::nullopt;
    }
    double travelled = 0.0;
    double height = 0.0;
    for (int tick = 1; tick <= kFlightCap; ++tick) {
        const double previousTravelled = travelled;
        const double previousHeight = height;
        travelled += horizontal;
        height += vertical;
        horizontal *= physics.drag;
        vertical *= physics.drag;
        vertical -= physics.gravity;
        if (travelled >= distance) {
            const double span = travelled - previousTravelled;
            if (span <= 0.0) {
                return Flight{height, tick};
            }
            const double ratio = (distance - previousTravelled) / span;
            return Flight{previousHeight + (height - previousHeight) * ratio, tick};
        }
    }
    return std::nullopt;
}

bool arcBlocked(ModuleContext &context, const CombatVec &eye, double yaw, const ProjectilePhysics &physics,
                double angle, double distance) {
    const double yawRadians = yaw * kPi / 180.0;
    const double directionX = -std::sin(yawRadians);
    const double directionZ = std::cos(yawRadians);
    double horizontal = physics.speed * std::cos(angle);
    double vertical = physics.speed * std::sin(angle);
    double travelled = 0.0;
    double height = 0.0;
    std::array<int, 3> last = {INT_MAX, INT_MAX, INT_MAX};
    for (int tick = 1; tick <= kFlightCap; ++tick) {
        for (int sample = 1; sample <= kArcSamples; ++sample) {
            const double fraction = static_cast<double>(sample) / kArcSamples;
            const double along = travelled + horizontal * fraction;
            const double up = height + vertical * fraction;
            if (along >= distance) {
                return false;
            }
            const CombatVec point{eye.x + directionX * along, eye.y + up, eye.z + directionZ * along};
            const std::array<int, 3> block = {static_cast<int>(std::floor(point.x)),
                                              static_cast<int>(std::floor(point.y)),
                                              static_cast<int>(std::floor(point.z))};
            if (block == last) {
                continue;
            }
            last = block;
            if (solidAt(context, point)) {
                return true;
            }
        }
        travelled += horizontal;
        height += vertical;
        horizontal *= physics.drag;
        vertical *= physics.drag;
        vertical -= physics.gravity;
    }
    return true;
}

}

double arrowSpeed(int drawTicks) {
    const double progress = static_cast<double>(drawTicks) / kFullBowDraw;
    const double power = std::clamp((progress * progress + progress * 2.0) / 3.0, 0.0, 1.0);
    return power * kMaxSpeed;
}

std::optional<ArrowSolution> solveArrow(ModuleContext &context, const CombatVec &eye, double yaw, double speed,
                                        double distance, double rise) {
    return solveProjectile(context, eye, yaw, {speed, kArrowGravity, kArrowDrag}, distance, rise);
}

std::optional<ArrowSolution> solveProjectile(ModuleContext &context, const CombatVec &eye, double yaw,
                                             const ProjectilePhysics &physics, double distance, double rise) {
    if (physics.speed <= 0.0 || distance <= 0.0) {
        return std::nullopt;
    }
    const double step = kPi / 180.0;
    const double low = -kPi / 2.0 * 0.98;
    const double high = kPi / 2.0 * 0.98;
    double previousAngle = 0.0;
    double previousHeight = 0.0;
    bool hasPrevious = false;
    for (double angle = low; angle <= high; angle += step) {
        const auto flight = simulate(physics, angle, distance);
        if (!flight) {
            hasPrevious = false;
            continue;
        }
        bool crossed = hasPrevious && ((previousHeight < rise) != (flight->height < rise));
        if (!hasPrevious && flight->height >= rise) {
            crossed = true;
        }
        if (crossed) {
            double lower = hasPrevious ? previousAngle : angle;
            double upper = angle;
            int solvedTicks = flight->ticks;
            for (int iteration = 0; iteration < kSolveSteps; ++iteration) {
                const double middle = (lower + upper) / 2.0;
                const auto midFlight = simulate(physics, middle, distance);
                if (!midFlight) {
                    lower = middle;
                    continue;
                }
                solvedTicks = midFlight->ticks;
                if ((midFlight->height < rise) == (previousHeight < rise)) {
                    lower = middle;
                } else {
                    upper = middle;
                }
            }
            const double solved = (lower + upper) / 2.0;
            if (!arcBlocked(context, eye, yaw, physics, solved, distance)) {
                return ArrowSolution{solved, solvedTicks};
            }
        }
        previousAngle = angle;
        previousHeight = flight->height;
        hasPrevious = true;
    }
    return std::nullopt;
}

}
