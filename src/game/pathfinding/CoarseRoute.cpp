#include "solar/game/pathfinding/CoarseRoute.h"
#include "solar/game/pathfinding/MotionMath.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <queue>
#include <unordered_map>

namespace solar {
namespace {
constexpr float kJumpRise = 1.25f;
constexpr float kDiagonalCost = 1.41421356f;
constexpr float kClimbTicks = 2.5f;
constexpr float kFallbackBreakTicks = 20.0f;
constexpr float kGoalRange = 0.75f;
constexpr std::array<std::array<int, 2>, 8> kDirections{{
    {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {-1, 1}, {1, -1}, {1, 1}}};

struct CellKey {
    int x, y, z;
    bool operator==(const CellKey &other) const { return x == other.x && y == other.y && z == other.z; }
};
struct CellHash {
    size_t operator()(const CellKey &key) const {
        size_t hash = std::hash<int>()(key.x);
        hash = hash * 31 + std::hash<int>()(key.y);
        return hash * 31 + std::hash<int>()(key.z);
    }
};
struct Node {
    MotionVector feet;
    float cost = 0.0f;
    size_t parent = 0;
};
struct Open {
    float score = 0.0f;
    float cost = 0.0f;
    size_t node = 0;
    bool operator>(const Open &other) const { return score > other.score; }
};
CellKey keyOf(const MotionVector &feet) {
    return {int(std::floor(feet.x)), int(std::lround(feet.y * 16.0f)), int(std::floor(feet.z))};
}
float horizontalDistance(const MotionVector &a, const MotionVector &b) {
    return std::sqrt((a - b).horizontalLengthSquared());
}
float goalDistance(const MotionVector &a, const MotionVector &b) { return std::sqrt((a - b).lengthSquared()); }

std::optional<float> passCost(const NavigationWorld &terrain, const MotionVector &origin,
                             const MotionVector &feet, const PathOptions &options, bool surfaceOnly,
                             const CoarseRoute::BreakCost &breaking) {
    if (!terrain.supported(feet) && !terrain.water(feet) && !terrain.climbable(feet)) return std::nullopt;
    auto blocked = terrain.blockers(feet, false);
    if (feet.y < origin.y - motion::StepHeight && horizontalDistance(feet, origin) > 0.1f) {
        const MotionVector crossing{feet.x, origin.y, feet.z};
        if (!terrain.safe(crossing, false)) return std::nullopt;
        for (const auto &block : terrain.blockers(crossing, false))
            if (std::find(blocked.begin(), blocked.end(), block) == blocked.end()) blocked.push_back(block);
    }
    if (blocked.empty() && terrain.clear(feet, false)) return 0.0f;
    if (surfaceOnly || !options.allowBreaking || !terrain.safe(feet, false)) return std::nullopt;
    float ticks = 0.0f;
    for (const auto &block : blocked) {
        if (std::find(options.reservedBlocks.begin(), options.reservedBlocks.end(), block) !=
            options.reservedBlocks.end()) return std::nullopt;
        const auto name = terrain.blockName(block);
        if (!terrain.breakable(block) ||
            (name && std::find(options.protectedBlocks.begin(), options.protectedBlocks.end(), *name) !=
                         options.protectedBlocks.end())) return std::nullopt;
        if (breaking) {
            const auto action = breaking(block, origin, terrain.supported(origin));
            if (!action || action->ticks > options.maximumBreakTicks) return std::nullopt;
            ticks += float(action->ticks + action->cooldownTicks);
        } else ticks += kFallbackBreakTicks;
    }
    return ticks;
}

std::vector<MotionVector> trace(const std::vector<Node> &nodes, size_t index) {
    std::vector<MotionVector> route;
    while (index != 0) {
        route.push_back(nodes[index].feet);
        index = nodes[index].parent;
    }
    std::reverse(route.begin(), route.end());
    return route;
}
}

struct CoarseRoute::Search {
    struct Expansion {
        size_t node = 0;
        size_t direction = 0;
        std::vector<float> levels;
        size_t level = 0;
        bool levelsReady = false;
        bool shaftDone = false;
        int medium = 0;
    };
    MotionVector start, goal;
    PathOptions options;
    bool surfaceOnly = false;
    BreakCost breaking;
    PathStatus status = PathStatus::Searching;
    std::vector<Node> nodes;
    std::priority_queue<Open, std::vector<Open>, std::greater<>> open;
    std::unordered_map<CellKey, float, CellHash> costs;
    std::optional<Expansion> expanding;
    size_t closest = 0;
    float closestDistance = 0.0f;
    float movementTicks = 5.0f;
    CoarseResult result;
};

CoarseRoute::CoarseRoute(const NavigationWorld &terrain) : terrain_(terrain) {}
CoarseRoute::~CoarseRoute() = default;
void CoarseRoute::cancel() {
    search_.reset();
    terrain_.endWatch();
}
PathStatus CoarseRoute::status() const { return search_ ? search_->status : PathStatus::Idle; }
const CoarseResult &CoarseRoute::result() const {
    static const CoarseResult empty;
    return search_ ? search_->result : empty;
}
void CoarseRoute::begin(const MotionVector &start, const MotionVector &goal, const PathOptions &options,
                        bool surfaceOnly, BreakCost breaking) {
    terrain_.beginWatch();
    search_ = std::make_unique<Search>();
    auto &s = *search_;
    s.start = start;
    s.goal = goal;
    s.options = options;
    s.surfaceOnly = surfaceOnly;
    s.breaking = std::move(breaking);
    s.closestDistance = goalDistance(start, goal);
    s.movementTicks = options.allowSprint ? 3.6f : 5.0f;
    if (!std::isfinite(s.closestDistance) || !terrain_.safe(start, false) ||
        (surfaceOnly && !terrain_.clear(goal, false))) {
        s.status = PathStatus::Unreachable;
        return;
    }
    s.nodes.push_back({start, 0.0f, 0});
    s.open.push({s.closestDistance * s.movementTicks, 0.0f, 0});
    s.costs[keyOf(start)] = 0.0f;
}

PathStatus CoarseRoute::advance() {
    if (!search_ || search_->status != PathStatus::Searching) return status();
    auto &s = *search_;
    if (terrain_.changed()) return s.status = PathStatus::Changed;
    const auto &options = s.options;
    const auto deadline = std::chrono::steady_clock::now() + options.coarseBudget;
    const size_t nodeLimit = std::min(kMaximumNodes, options.maximumNodes);
    const float drop = std::max(options.maximumDrop, float(options.maximumWaterDrop));
    auto enqueue = [&](const MotionVector &next, float cost, size_t parent) {
        const auto key = keyOf(next);
        const auto previous = s.costs.find(key);
        if (previous != s.costs.end() && previous->second <= cost) return;
        s.costs[key] = cost;
        s.nodes.push_back({next, cost, parent});
        const size_t index = s.nodes.size() - 1;
        const float distance = goalDistance(next, s.goal);
        if (distance < s.closestDistance) {
            s.closestDistance = distance;
            s.closest = index;
        }
        s.open.push({cost + distance * s.movementTicks, cost, index});
    };
    do {
        if (s.nodes.size() >= nodeLimit) {
            s.status = PathStatus::Exhausted;
            break;
        }
        if (!s.expanding) {
            if (s.open.empty()) {
                s.status = PathStatus::Unreachable;
                break;
            }
            const auto current = s.open.top();
            s.open.pop();
            const auto node = s.nodes[current.node];
            const auto known = s.costs.find(keyOf(node.feet));
            if (known == s.costs.end() || current.cost > known->second) continue;
            if (horizontalDistance(node.feet, s.goal) <= kGoalRange &&
                std::abs(node.feet.y - s.goal.y) <= 0.25f) {
                s.result = {trace(s.nodes, current.node), true, node.cost};
                return s.status = PathStatus::Found;
            }
            s.expanding = Search::Expansion{};
            s.expanding->node = current.node;
        }
        auto &expansion = *s.expanding;
        const auto node = s.nodes[expansion.node];
        const auto feet = node.feet;
        if (!expansion.shaftDone) {
            expansion.shaftDone = true;
            if (!s.surfaceOnly && options.allowBreaking && options.maximumDrop >= 1.0f && s.goal.y < feet.y - 0.5f) {
                const MotionVector below{feet.x, std::floor(feet.y + 0.001f) - 1.0f, feet.z};
                if (const auto extra = passCost(terrain_, feet, below, options, false, s.breaking))
                    enqueue(below, node.cost + s.movementTicks + *extra, expansion.node);
            }
            continue;
        }
        if (expansion.direction < kDirections.size()) {
            const auto [dx, dz] = kDirections[expansion.direction];
            const int x = int(std::floor(feet.x)), z = int(std::floor(feet.z));
            if (!expansion.levelsReady) {
                expansion.levels = terrain_.surfaces(x + dx, z + dz, feet.y - drop, feet.y + kJumpRise);
                expansion.level = 0;
                expansion.levelsReady = true;
            }
            if (expansion.level >= expansion.levels.size()) {
                ++expansion.direction;
                expansion.levelsReady = false;
                continue;
            }
            const float level = expansion.levels[expansion.level++];
            const MotionVector next{x + dx + 0.5f, level, z + dz + 0.5f};
            const bool water = terrain_.water(next), climb = terrain_.climbable(next);
            if ((water && !options.allowSwimming) || (climb && !options.allowClimbing) ||
                (!options.allowJump && level - feet.y > motion::StepHeight && !water && !climb) ||
                feet.y - level > (water ? float(options.maximumWaterDrop) : options.maximumDrop)) continue;
            if (s.surfaceOnly) {
                const float clearanceY = std::max(feet.y, level);
                if (!terrain_.clear({next.x, clearanceY, next.z}, false) ||
                    !terrain_.clear({feet.x, clearanceY, feet.z}, false)) continue;
                if (dx && dz &&
                    (!terrain_.clear({next.x, clearanceY, feet.z}, false) ||
                     !terrain_.clear({feet.x, clearanceY, next.z}, false))) continue;
            }
            const auto extra = passCost(terrain_, feet, next, options, s.surfaceOnly, s.breaking);
            if (!extra) continue;
            const float step = dx && dz ? kDiagonalCost : 1.0f;
            const float cost = node.cost + step * s.movementTicks + std::max(0.0f, level - feet.y) * kClimbTicks + *extra;
            enqueue(next, cost, expansion.node);
            continue;
        }
        const bool medium = (terrain_.water(feet) && options.allowSwimming) ||
                            (terrain_.climbable(feet) && options.allowClimbing);
        if (medium && expansion.medium < 2) {
            const int dy = expansion.medium++ == 0 ? -1 : 1;
            const MotionVector next{feet.x, feet.y + float(dy), feet.z};
            if (const auto extra = passCost(terrain_, feet, next, options, s.surfaceOnly, s.breaking))
                enqueue(next, node.cost + s.movementTicks + *extra, expansion.node);
            continue;
        }
        s.expanding.reset();
    } while (std::chrono::steady_clock::now() < deadline);
    s.result = {trace(s.nodes, s.closest), false, s.nodes.empty() ? 0.0f : s.nodes[s.closest].cost};
    return s.status;
}

CoarseResult CoarseRoute::find(const NavigationWorld &terrain, const MotionVector &start, const MotionVector &goal,
                               const PathOptions &options) {
    CoarseRoute route(terrain);
    route.begin(start, goal, options);
    route.advance();
    return route.result();
}
}
