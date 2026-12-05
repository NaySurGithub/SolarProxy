#pragma once

#include "solar/game/pathfinding/NavigationWorld.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace solar {

struct PathQuery {
    MovementSimulator start;
    MotionVector destination;
    float yaw = 0.0f;
    PathOptions options;
    PathMaterial material;
    MotionInput equipment;
    bool stopAtDestination = true;
};

class Pathfinder {
public:
    using BreakCost = std::function<std::optional<PathAction>(const BlockPos &, const MotionVector &, bool)>;

    Pathfinder(const NavigationWorld &world, BreakCost breaking);
    ~Pathfinder();
    void begin(const PathQuery &query);
    PathStatus advance();
    PathStatus status() const;
    const std::vector<PathStep> &path() const;
    const std::vector<PathStep> &partialPath() const;
    std::optional<MovementSimulator> partialMotion() const;
    float partialYaw() const;
    bool partialPending() const;
    std::optional<MovementSimulator> terminalMotion() const;
    float terminalYaw() const;
    void cancel();

    static MotionInput steer(const MovementSimulator &motion, const PathStep &step, float yaw, int elapsed,
                             const PathOptions &options, const MotionInput &equipment = {});
    static bool arrived(const MovementSimulator &motion, const PathStep &step, const NavigationWorld &world,
                        const PathOptions &options, const PathChanges &changes = {});

private:
    void publishPartial() const;
    struct Search;
    NavigationWorld world_;
    BreakCost breaking_;
    std::unique_ptr<Search> search_;
};

}
