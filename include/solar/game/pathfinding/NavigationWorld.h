#pragma once

#include "solar/game/pathfinding/NavigationTypes.h"

#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

namespace solar {

class BlockWorld;
struct BlockLookup;

class NavigationWorld {
public:
    explicit NavigationWorld(const BlockWorld &blocks);
    uint64_t revision() const;
    void beginWatch() const;
    void endWatch() const;
    bool changed() const;
    void watchRoute(const MotionVector &start, const std::vector<PathStep> &path, size_t first) const;
    int minimumY() const;
    int maximumY() const;
    bool known(const BlockPos &block) const;
    std::optional<std::string> blockName(const BlockPos &block) const;
    bool air(const BlockPos &block, const PathChanges &changes = {}) const;
    bool dangerous(const BlockPos &block) const;
    bool breakable(const BlockPos &block) const;
    bool water(const MotionVector &position, const PathChanges &changes = {}) const;
    bool climbable(const MotionVector &position, const PathChanges &changes = {}) const;
    MotionCell cell(int x, int y, int z, const PathChanges &changes, bool &unknown) const;
    std::vector<CollisionBox> boxes(const BlockPos &block, const PathChanges &changes = {}) const;
    bool safe(const MotionVector &feet, bool sneak, const PathChanges &changes = {}) const;
    bool clear(const MotionVector &feet, bool sneak, const PathChanges &changes = {}) const;
    bool supported(const MotionVector &feet, const PathChanges &changes = {}) const;
    std::vector<BlockPos> blockers(const MotionVector &feet, bool sneak, const PathChanges &changes = {}) const;
    std::vector<float> surfaces(int x, int z, float low, float high, const PathChanges &changes = {}) const;
    std::optional<BlockAim> aim(const MotionVector &eye, const BlockPos &target, const PathChanges &changes = {}) const;
    std::optional<BlockAim> placement(const MotionVector &eye, const BlockPos &target,
                                      const PathChanges &changes = {}) const;
    bool simulate(MovementSimulator &simulator, const MotionInput &input, MotionTick &tick,
                  const PathChanges &changes = {}) const;

private:
    struct ColumnWatch {
        int x = 0;
        int z = 0;
        uint64_t revision = 0;
        std::unordered_map<uint64_t, std::optional<uint32_t>> cells;
    };
    BlockLookup read(int x, int y, int z, size_t layer = 0) const;
    const BlockWorld &blocks_;
    mutable bool watching_ = false;
    mutable int clearableFromY_ = std::numeric_limits<int>::max();
    mutable std::unordered_map<uint64_t, ColumnWatch> watched_;
};

}
