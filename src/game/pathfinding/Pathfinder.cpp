#include "solar/game/pathfinding/Pathfinder.h"

#include "solar/game/pathfinding/MotionMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <tuple>
#include <unordered_map>

namespace solar {

namespace {
constexpr float kJumpPenalty = 6.0f;
}
namespace {

float squaredDistance(const MotionVector &a, const MotionVector &b) {
    return (a - b).lengthSquared();
}
float horizontal(const MotionVector &a) {
    return std::sqrt(a.horizontalLengthSquared());
}

constexpr float kSpeedBucket = 0.07f;
constexpr float kWalkSpeed = 0.20f;
constexpr float kSprintSpeed = 0.28f;
constexpr float kSprintDistance = 0.8f;

float turn(float from, float to, float limit) {
    return std::remainder(from + std::clamp(std::remainder(to - from, 360.0f), -limit, limit), 360.0f);
}

using ChangeKey = std::vector<std::array<int, 4>>;

struct ChangeHash {
    size_t operator()(const ChangeKey &changes) const {
        size_t hash = 0;
        for (const auto &change : changes) {
            for (int value : change) {
                hash ^= std::hash<int>{}(value) + size_t(0x9e3779b9) + (hash << 6) + (hash >> 2);
            }
        }
        return hash;
    }
};

struct NodeKey {
    int x;
    int y;
    int z;
    int heading;
    int speed;
    size_t changes;
    bool operator==(const NodeKey &b) const {
        return std::tie(x, y, z, heading, speed, changes) == std::tie(b.x, b.y, b.z, b.heading, b.speed, b.changes);
    }
};

struct NodeHash {
    size_t operator()(const NodeKey &key) const {
        size_t hash = key.changes;
        for (int value : {key.x, key.y, key.z, key.heading, key.speed}) {
            hash ^= std::hash<int>{}(value) + size_t(0x9e3779b9) + (hash << 6) + (hash >> 2);
        }
        return hash;
    }
};

}

struct Pathfinder::Search {
    struct Node {
        MovementSimulator motion;
        float yaw = 0.0f;
        float cost = 0.0f;
        size_t parent = 0;
        PathStep edge;
        PathChanges changes;
    };
    struct Open {
        float score;
        size_t node;
        bool operator<(const Open &other) const {
            return score > other.score;
        }
    };
    struct Trial {
        size_t parent = 0;
        MovementSimulator motion;
        float yaw = 0.0f;
        PathStep edge;
        PathChanges changes;
        int elapsed = 0;
        float peak = 0.0f;
        bool settled = true;
    };
    struct Publication {
        size_t node = 0;
        MovementSimulator motion;
        float yaw = 0.0f;
        PathStep last;
        int settlingTicks = 0;
        size_t trace = 0;
        std::vector<PathStep> reverse;
        bool settled = false;
    };
    PathQuery query;
    uint64_t revision = 0;
    PathStatus status = PathStatus::Searching;
    std::vector<Node> nodes;
    std::priority_queue<Open> open;
    std::unordered_map<NodeKey, float, NodeHash> costs;
    std::unordered_map<ChangeKey, size_t, ChangeHash> changeSets;

    NodeKey key(const MovementSimulator &motion, float yaw, const PathChanges &changes) {
        std::map<BlockPos, bool> latest;
        for (const auto &change : changes) {
            latest[change.block] = change.solid;
        }
        ChangeKey canonical;
        canonical.reserve(latest.size());
        for (const auto &[block, solid] : latest) {
            canonical.push_back({block.x, block.y, block.z, solid ? 1 : 0});
        }
        const auto identity = changeSets.emplace(std::move(canonical), changeSets.size()).first->second;
        const auto &p = motion.position();
        return {int(std::floor(p.x)),
                int(std::lround(p.y * 16.0f)),
                int(std::floor(p.z)),
                int(std::lround(std::remainder(yaw, 360.0f) / 45.0f)),
                int(std::lround(horizontal(motion.currentVelocity()) / kSpeedBucket)),
                identity};
    }
    std::vector<PathStep> result;
    std::vector<PathStep> candidates;
    size_t candidateIndex = 0;
    size_t expanding = 0;
    std::optional<Trial> trial;
    size_t visited = 0;
    size_t best = 0;
    size_t published = 0;
    float bestDistance = 0.0f;
    std::vector<PathStep> partial;
    std::optional<MovementSimulator> partialEnd;
    std::optional<MovementSimulator> terminalEnd;
    float partialEndYaw = 0.0f;
    float terminalEndYaw = 0.0f;
    std::optional<Publication> publication;
};

Pathfinder::Pathfinder(const NavigationWorld &world, BreakCost breaking)
    : world_(world), breaking_(std::move(breaking)) {
}
Pathfinder::~Pathfinder() = default;
void Pathfinder::cancel() {
    search_.reset();
}
PathStatus Pathfinder::status() const {
    return search_ ? search_->status : PathStatus::Idle;
}
const std::vector<PathStep> &Pathfinder::path() const {
    static const std::vector<PathStep> empty;
    return search_ ? search_->result : empty;
}

void Pathfinder::publishPartial() const {
    if (!search_ || search_->status == PathStatus::Changed || search_->best == 0) return;
    auto &s = *search_;
    if (s.status != PathStatus::Searching && world_.changed()) {
        s.status = PathStatus::Changed;
        s.publication.reset();
        s.partial.clear();
        s.partialEnd.reset();
        return;
    }
    if (!s.publication) {
        if (s.published == s.best) return;
        const auto &node = s.nodes[s.best];
        constexpr float minimumProgress = 0.75f;
        if (std::sqrt(squaredDistance(s.query.start.position(), s.query.destination)) -
                std::sqrt(squaredDistance(node.motion.position(), s.query.destination)) < minimumProgress) {
            s.published = s.best;
            return;
        }
        Search::Publication pending;
        pending.node = s.best;
        pending.trace = s.best;
        pending.motion = node.motion;
        pending.yaw = node.yaw;
        pending.last = node.edge;
        pending.last.stop = true;
        s.publication = std::move(pending);
    }
    const auto deadline = std::chrono::steady_clock::now() + s.query.options.searchBudget;
    auto &pending = *s.publication;
    const auto &changes = s.nodes[pending.node].changes;
    auto reject = [&]() {
        s.published = pending.node;
        s.publication.reset();
    };
    while (!pending.settled) {
        if (arrived(pending.motion, pending.last, world_, s.query.options, changes)) {
            pending.settled = true;
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) return;
        if (++pending.settlingTicks > s.query.options.maximumEdgeTicks) {
            reject();
            return;
        }
        const auto input = steer(pending.motion, pending.last, pending.yaw, pending.settlingTicks,
                                 s.query.options, s.query.equipment);
        MotionTick tick;
        if (!world_.simulate(pending.motion, input, tick, changes)) {
            reject();
            return;
        }
        pending.yaw = input.yaw;
    }
    while (pending.trace != 0) {
        if (std::chrono::steady_clock::now() >= deadline) return;
        pending.reverse.push_back(s.nodes[pending.trace].edge);
        pending.trace = s.nodes[pending.trace].parent;
    }
    std::reverse(pending.reverse.begin(), pending.reverse.end());
    pending.reverse.back().destination = pending.motion.position();
    pending.reverse.back().stop = true;
    pending.reverse.back().ticks += pending.settlingTicks;
    s.partial = std::move(pending.reverse);
    s.partialEnd = pending.motion;
    s.partialEndYaw = pending.yaw;
    s.published = pending.node;
    s.publication.reset();
}

const std::vector<PathStep> &Pathfinder::partialPath() const {
    publishPartial();
    static const std::vector<PathStep> empty;
    return search_ ? search_->partial : empty;
}
std::optional<MovementSimulator> Pathfinder::partialMotion() const {
    return search_ ? search_->partialEnd : std::nullopt;
}
float Pathfinder::partialYaw() const { return search_ ? search_->partialEndYaw : 0.0f; }
bool Pathfinder::partialPending() const { return search_ && search_->publication.has_value(); }
std::optional<MovementSimulator> Pathfinder::terminalMotion() const {
    return search_ ? search_->terminalEnd : std::nullopt;
}
float Pathfinder::terminalYaw() const { return search_ ? search_->terminalEndYaw : 0.0f; }

void Pathfinder::begin(const PathQuery &query) {
    world_.beginWatch();
    search_ = std::make_unique<Search>();
    auto &s = *search_;
    s.query = query;
    s.bestDistance = squaredDistance(query.start.position(), query.destination);
    s.revision = world_.revision();
    if (!world_.safe(query.start.position(), query.start.sneaking()) || !std::isfinite(query.destination.x) ||
        !std::isfinite(query.destination.y) || !std::isfinite(query.destination.z) ||
        std::abs(query.destination.x) > 30000000.0f || std::abs(query.destination.z) > 30000000.0f ||
        query.destination.y < world_.minimumY() || query.destination.y > world_.maximumY()) {
        s.status = PathStatus::Unreachable;
        return;
    }
    s.nodes.push_back({query.start, query.yaw, 0.0f, 0, {}, {}});
    s.open.push({0.0f, 0});
    s.costs.emplace(s.key(query.start, query.yaw, {}), 0.0f);
}

MotionInput Pathfinder::steer(const MovementSimulator &state, const PathStep &step, float yaw, int elapsed,
                              const PathOptions &options, const MotionInput &equipment) {
    MotionInput input = equipment;
    const auto delta = step.destination - state.position();
    const float distance = horizontal(delta);
    const float desiredYaw =
        distance > options.arrivalTolerance ? std::atan2(-delta.x, delta.z) * 180.0f / motion::Pi : yaw;
    input.yaw = turn(yaw, desiredYaw, options.turnDegreesPerTick);
    input.pitch = step.travel == PathTravel::Swim
                      ? std::clamp(-std::atan2(delta.y, std::max(distance, 0.1f)) * 180.0f / motion::Pi, -70.0f, 70.0f)
                      : 0.0f;
    input.sneak = step.travel == PathTravel::Sneak;
    input.sprint =
        (step.travel == PathTravel::Sprint || step.travel == PathTravel::Swim) &&
        options.allowSprint && (!step.stop || distance > kSprintDistance);
    const auto velocity = state.currentVelocity();
    const float cap = input.sprint ? kSprintSpeed : kWalkSpeed;
    const float desiredSpeed = step.stop ? std::min(distance * 0.6f, cap) : cap;
    const float threshold = step.stop ? options.arrivalTolerance * 0.5f : 0.0f;
    const float desiredX = distance > threshold ? delta.x * desiredSpeed / std::max(distance, 0.001f) : 0.0f;
    const float desiredZ = distance > threshold ? delta.z * desiredSpeed / std::max(distance, 0.001f) : 0.0f;
    const float gain = state.grounded() ? 8.0f : 12.0f;
    const float x = (desiredX - velocity.x) * gain;
    const float z = (desiredZ - velocity.z) * gain;
    const float angle = input.yaw * motion::Pi / 180.0f;
    input.forward = std::clamp(-x * std::sin(angle) + z * std::cos(angle), -1.0f, 1.0f);
    input.sideways = std::clamp(x * std::cos(angle) + z * std::sin(angle), -1.0f, 1.0f);
    input.jump = options.allowJump && step.travel == PathTravel::Jump && elapsed < options.maximumEdgeTicks &&
                 state.grounded() && distance > 0.3f &&
                 std::abs(std::remainder(desiredYaw - input.yaw, 360.0f)) <= options.turnDegreesPerTick;
    if (step.travel == PathTravel::Climb || step.travel == PathTravel::Swim) {
        input.jump = delta.y > 0.1f && (step.travel == PathTravel::Swim || options.allowJump);
    }
    if (step.travel == PathTravel::Climb && std::abs(delta.y) <= 0.1f) {
        input.sneak = true;
    }
    input.elytra = false;
    input.riptide = 0;
    input.usingItem = false;
    return input;
}

bool Pathfinder::arrived(const MovementSimulator &motion, const PathStep &step, const NavigationWorld &world,
                         const PathOptions &options, const PathChanges &changes) {
    const auto delta = step.destination - motion.position();
    const bool medium = world.water(motion.position(), changes) || world.climbable(motion.position(), changes);
    if (!motion.grounded() && !medium) {
        return false;
    }
    if (!step.stop) {
        return horizontal(delta) <= options.passTolerance && std::abs(delta.y) <= options.passHeight;
    }
    return horizontal(delta) <= options.arrivalTolerance && std::abs(delta.y) <= options.arrivalTolerance &&
           horizontal(motion.currentVelocity()) <= options.stopSpeed;
}

PathStatus Pathfinder::advance() {
    if (!search_ || search_->status != PathStatus::Searching) {
        return status();
    }
    auto &s = *search_;
    if (world_.changed()) {
        return s.status = PathStatus::Changed;
    }
    const auto &options = s.query.options;
    const auto deadline = std::chrono::steady_clock::now() + options.searchBudget;
    auto heuristic = [&](const MotionVector &p) {
        const auto delta = s.query.destination - p;
        const float speed = std::max(0.28f, s.query.start.speed() * motion::SprintSpeedMultiplier / (1.0f - 0.546f));
        const float horizontalTicks = horizontal(delta) / speed;
        const float verticalTicks = delta.y >= 0.0f
                                        ? delta.y / motion::JumpVelocity
                                        : -delta.y / (motion::NormalGravity / (1.0f - motion::GravityMultiplier));
        return options.heuristicWeight * std::max(horizontalTicks, verticalTicks);
    };
    auto finish = [&](size_t index) {
        s.terminalEnd = s.nodes[index].motion;
        s.terminalEndYaw = s.nodes[index].yaw;
        while (index != 0) {
            s.result.push_back(s.nodes[index].edge);
            index = s.nodes[index].parent;
        }
        std::reverse(s.result.begin(), s.result.end());
        s.status = PathStatus::Found;
    };
    auto inside = [&](const MotionVector &p) {
        const auto start = s.query.start.position();
        return p.x >= std::min(start.x, s.query.destination.x) - options.margin &&
               p.x <= std::max(start.x, s.query.destination.x) + options.margin &&
               p.z >= std::min(start.z, s.query.destination.z) - options.margin &&
               p.z <= std::max(start.z, s.query.destination.z) + options.margin;
    };
    do {
        if (s.trial && !s.trial->settled) {
            auto &t = *s.trial;
            MotionInput idle = s.query.equipment;
            idle.yaw = t.yaw;
            MotionTick tick;
            const bool valid = world_.simulate(t.motion, idle, tick, t.changes);
            ++t.elapsed;
            if (!valid || t.elapsed > options.maximumEdgeTicks) {
                s.trial.reset();
                continue;
            }
            const bool medium = world_.water(tick.position, t.changes) || world_.climbable(tick.position, t.changes);
            t.settled = horizontal(t.motion.currentVelocity()) <= options.stopSpeed && (tick.onGround || medium);
            continue;
        }
        if (s.trial) {
            auto &t = *s.trial;
            const MotionInput input = steer(t.motion, t.edge, t.yaw, t.elapsed, options, s.query.equipment);
            MotionTick tick;
            const bool valid = world_.simulate(t.motion, input, tick, t.changes);
            t.yaw = input.yaw;
            ++t.elapsed;
            t.peak = std::max(t.peak, tick.position.y);
            const bool waterLanding = world_.water(t.edge.destination, t.changes);
            const bool unsafeFall =
                t.peak - tick.position.y > (waterLanding ? float(options.maximumWaterDrop) : options.maximumDrop) &&
                t.edge.travel != PathTravel::Swim && t.edge.travel != PathTravel::Climb;
            if (!valid || t.elapsed > options.maximumEdgeTicks || !inside(tick.position) || unsafeFall) {
                s.trial.reset();
                continue;
            }
            if (!arrived(t.motion, t.edge, world_, options, t.changes)) {
                continue;
            }
            auto &parent = s.nodes[t.parent];
            float cost = parent.cost + float(t.elapsed);
            if (t.edge.travel == PathTravel::Jump) cost += kJumpPenalty;
            for (const auto &action : t.edge.actions) {
                cost += float(action.ticks + action.cooldownTicks);
            }
            const auto nodeKey = s.key(t.motion, t.yaw, t.changes);
            auto previous = s.costs.find(nodeKey);
            if (previous == s.costs.end() || previous->second > cost) {
                s.costs[nodeKey] = cost;
                t.edge.ticks = t.elapsed;
                const size_t index = s.nodes.size();
                s.nodes.push_back({t.motion, t.yaw, cost, t.parent, t.edge, t.changes});
                const float remaining = squaredDistance(t.motion.position(), s.query.destination);
                if (remaining < s.bestDistance) {
                    s.bestDistance = remaining;
                    s.best = index;
                }
                if (s.nodes.size() >= options.maximumNodes) {
                    return s.status = PathStatus::Exhausted;
                }
                s.open.push({cost + heuristic(t.motion.position()), index});
            }
            s.trial.reset();
            continue;
        }
        if (s.candidateIndex < s.candidates.size()) {
            PathStep edge = s.candidates[s.candidateIndex++];
            const auto &parent = s.nodes[s.expanding];
            PathChanges changes = parent.changes;
            const auto origin = parent.motion.position();
            const MotionVector eye{origin.x, origin.y + kPlayerEyeHeight, origin.z};
            if (!edge.actions.empty()) {
                const auto &place = edge.actions.front();
                if (!options.allowPlacement ||
                    (!options.placementBlocks.empty() &&
                     std::find(options.placementBlocks.begin(), options.placementBlocks.end(), place.item) ==
                         options.placementBlocks.end())) {
                    continue;
                }
                const auto used = std::count_if(changes.begin(), changes.end(), [](const auto &v) {
                    return v.solid;
                });
                if (used >= s.query.material.count || !world_.placement(eye, place.block, changes)) {
                    continue;
                }
                changes.push_back({place.block, true});
            }
            auto blocked = world_.blockers(edge.destination, edge.travel == PathTravel::Sneak, changes);
            if (edge.destination.y < origin.y - motion::StepHeight &&
                horizontal(edge.destination - origin) > 0.1f) {
                const auto crossing = world_.blockers({edge.destination.x, origin.y, edge.destination.z}, false, changes);
                for (const auto &block : crossing)
                    if (std::find(blocked.begin(), blocked.end(), block) == blocked.end()) blocked.push_back(block);
            }
            bool possible = true;
            while (!blocked.empty()) {
                if (!options.allowBreaking || !breaking_) {
                    possible = false;
                    break;
                }
                bool removed = false;
                for (auto i = blocked.begin(); i != blocked.end(); ++i) {
                    if (std::find(options.reservedBlocks.begin(), options.reservedBlocks.end(), *i) !=
                        options.reservedBlocks.end()) continue;
                    const auto name = world_.blockName(*i);
                    if (name && std::find(options.protectedBlocks.begin(), options.protectedBlocks.end(), *name) !=
                                    options.protectedBlocks.end()) {
                        continue;
                    }
                    if (!world_.known(*i) || world_.dangerous(*i) || !world_.aim(eye, *i, changes)) {
                        continue;
                    }
                    const auto action = breaking_(*i, origin, parent.motion.grounded());
                    if (!action || action->ticks > options.maximumBreakTicks) {
                        continue;
                    }
                    edge.actions.push_back(*action);
                    changes.push_back({*i, false});
                    blocked.erase(i);
                    removed = true;
                    break;
                }
                if (!removed || changes.size() > options.maximumChanges) {
                    possible = false;
                    break;
                }
            }
            if (!possible || changes.size() > options.maximumChanges ||
                !world_.clear(edge.destination, edge.travel == PathTravel::Sneak, changes) ||
                (!world_.supported(edge.destination, changes) && !world_.water(edge.destination, changes) &&
                 !world_.climbable(edge.destination, changes))) {
                continue;
            }
            const bool settled = edge.actions.empty();
            s.trial = Search::Trial{s.expanding, parent.motion, parent.yaw, edge, changes, 0, origin.y, settled};
            continue;
        }
        if (s.open.empty()) {
            return s.status = PathStatus::Unreachable;
        }
        const auto current = s.open.top();
        s.open.pop();
        const auto &node = s.nodes[current.node];
        const auto known = s.costs.find(s.key(node.motion, node.yaw, node.changes));
        if (known == s.costs.end() || node.cost != known->second) {
            continue;
        }
        if (++s.visited >= options.maximumNodes) {
            return s.status = PathStatus::Exhausted;
        }
        const auto p = node.motion.position();
        const bool reached =
            s.query.stopAtDestination
                ? squaredDistance(p, s.query.destination) <=
                          options.arrivalTolerance * options.arrivalTolerance * 2.0f &&
                      horizontal(node.motion.currentVelocity()) <= options.stopSpeed
                : horizontal(s.query.destination - p) <= options.passTolerance &&
                      std::abs(s.query.destination.y - p.y) <= options.passHeight;
        if (reached) {
            finish(current.node);
            return s.status;
        }
        s.expanding = current.node;
        s.candidates.clear();
        s.candidateIndex = 0;
        if (horizontal(s.query.destination - p) < 1.5f && std::abs(s.query.destination.y - p.y) < 0.7f) {
            s.candidates.push_back({s.query.destination, PathTravel::Walk, {}, 0, s.query.stopAtDestination});
        }
        float jumpY = 0.0f;
        float velocity = motion::JumpVelocity;
        auto probe = node.motion;
        MotionInput jump = s.query.equipment;
        jump.jump = true;
        MotionTick launched;
        if (world_.simulate(probe, jump, launched, node.changes) && launched.startedJump) {
            velocity = launched.movement.y;
        }
        for (int i = 0; i < options.maximumEdgeTicks && velocity > 0.0f; ++i) {
            jumpY += velocity;
            velocity = (velocity - motion::NormalGravity) * motion::GravityMultiplier;
        }
        jumpY = std::min(jumpY, 8.0f);
        const int x = int(std::floor(p.x));
        const int z = int(std::floor(p.z));
        const bool inWater = world_.water(p, node.changes);
        const bool onClimb = world_.climbable(p, node.changes);
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz) {
                if (dx == 0 && dz == 0) {
                    if (options.allowBreaking && options.maximumDrop >= 1.0f && node.motion.grounded() &&
                        s.query.destination.y < p.y - options.arrivalTolerance) {
                        const MotionVector below{p.x, std::floor(p.y + 0.001f) - 1.0f, p.z};
                        if (world_.supported(below, node.changes) && world_.safe(below, false, node.changes))
                            s.candidates.push_back({below, PathTravel::Walk, {}, 0, true});
                    }
                    if ((inWater && options.allowSwimming) || (onClimb && options.allowClimbing)) {
                        for (int dy : {-1, 1}) {
                            s.candidates.push_back(
                                {{p.x, p.y + dy, p.z}, inWater ? PathTravel::Swim : PathTravel::Climb, {}, 0});
                        }
                    }
                    continue;
                }
                for (int span = 1; span <= options.maximumJumpSpan; ++span) {
                    const int nx = x + dx * span;
                    const int nz = z + dz * span;
                    if (span > 1) {
                        const auto before = world_.surfaces(x + dx * (span - 1), z + dz * (span - 1),
                                                            p.y - motion::StepHeight, p.y + motion::StepHeight,
                                                            node.changes);
                        if (!before.empty()) break;
                    }
                    const auto levels =
                        world_.surfaces(nx, nz, p.y - std::max(options.maximumDrop, float(options.maximumWaterDrop)),
                                        p.y + jumpY, node.changes);
                    for (const float y : levels) {
                        const MotionVector target{nx + 0.5f, y, nz + 0.5f};
                        if (!inside(target)) {
                            continue;
                        }
                        const bool water = world_.water(target, node.changes);
                        const bool climb = world_.climbable(target, node.changes);
                        if (p.y - y > (water ? float(options.maximumWaterDrop) : options.maximumDrop) && !climb) {
                            continue;
                        }
                        if (water && !options.allowSwimming) {
                            continue;
                        }
                        if (climb && !options.allowClimbing) {
                            continue;
                        }
                        PathTravel travel = water || inWater                           ? PathTravel::Swim
                                            : climb || onClimb                         ? PathTravel::Climb
                                            : span > 1 || y - p.y > motion::StepHeight ? PathTravel::Jump
                                                                                       : PathTravel::Walk;
                        if (travel == PathTravel::Jump && !options.allowJump) {
                            continue;
                        }
                        s.candidates.push_back({target, travel, {}, 0});
                        if (span == 1 && travel == PathTravel::Walk) {
                            if (options.allowSprint) {
                                s.candidates.push_back({target, PathTravel::Sprint, {}, 0});
                            }
                            s.candidates.push_back({target, PathTravel::Sneak, {}, 0});
                        }
                    }
                    if (span == 1 && options.allowPlacement && s.query.material.count > 0) {
                        for (int rise : {0, 1}) {
                            if (rise && !options.allowJump) {
                                continue;
                            }
                            const BlockPos placed{nx, int(std::floor(p.y)) - 1 + rise, nz};
                            if (!world_.air(placed, node.changes)) {
                                continue;
                            }
                            PathStep edge{{nx + 0.5f, float(placed.y + 1), nz + 0.5f},
                                          rise ? PathTravel::Jump : PathTravel::Sneak,
                                          {},
                                          0};
                            edge.actions.push_back(
                                {PathActionKind::Place, placed, s.query.material.item, -1, options.placementTicks});
                            s.candidates.push_back(std::move(edge));
                        }
                    }
                }
            }
        }
        std::stable_sort(s.candidates.begin(), s.candidates.end(), [&](const PathStep &a, const PathStep &b) {
            return squaredDistance(a.destination, s.query.destination) < squaredDistance(b.destination, s.query.destination);
        });
    } while (std::chrono::steady_clock::now() < deadline);
    return s.status;
}

}
