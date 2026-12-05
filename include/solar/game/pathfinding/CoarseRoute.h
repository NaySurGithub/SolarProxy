#pragma once

#include "solar/game/pathfinding/NavigationWorld.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace solar {

struct CoarseResult {
    std::vector<MotionVector> waypoints;
    bool reached = false;
    float cost = 0.0f;
};

class CoarseRoute {
public:
    static constexpr size_t kMaximumNodes = 20000;

    using BreakCost = std::function<std::optional<PathAction>(const BlockPos &, const MotionVector &, bool)>;
    explicit CoarseRoute(const NavigationWorld &terrain);
    ~CoarseRoute();
    void begin(const MotionVector &start, const MotionVector &goal, const PathOptions &options,
               bool surfaceOnly = false, BreakCost breaking = {});
    PathStatus advance();
    PathStatus status() const;
    const CoarseResult &result() const;
    void cancel();

    static CoarseResult find(const NavigationWorld &terrain, const MotionVector &start, const MotionVector &goal,
                             const PathOptions &options);

private:
    struct Search;
    NavigationWorld terrain_;
    std::unique_ptr<Search> search_;
};

}
