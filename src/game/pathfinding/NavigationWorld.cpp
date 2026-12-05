#include "solar/game/pathfinding/NavigationWorld.h"

#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/MotionMath.h"
#include "solar/game/world/BlockWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace solar {
namespace {

const std::array<BlockPos, 6> kFaces{{{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}}};

BlockPos cellOf(const MotionVector &p) {
    return {int(std::floor(p.x)), int(std::floor(p.y)), int(std::floor(p.z))};
}

CollisionBox body(const MotionVector &p, bool sneak) {
    return {p.x - 0.2999f,
            p.y + 0.001f,
            p.z - 0.2999f,
            p.x + 0.2999f,
            p.y + (sneak ? motion::SneakingHeight : motion::StandingHeight) - 0.001f,
            p.z + 0.2999f};
}

bool isAir(const BlockLookup &lookup) {
    return lookup.found() && (lookup.state->name == "minecraft:air" || lookup.state->name == "minecraft:cave_air" ||
                              lookup.state->name == "minecraft:void_air");
}

const CollisionState *collisionOf(const BlockPalette &palette, uint32_t networkId) {
    const auto *state = palette.state(networkId);
    if (!state || state->name == "minecraft:air" || state->name == "minecraft:cave_air" ||
        state->name == "minecraft:void_air") {
        return nullptr;
    }
    const auto &table = BlockCollisions::shared();
    const auto *collision = table.find(state->hash);
    return collision ? collision : table.fullBlock();
}

bool sameCollision(const BlockPalette &palette, uint32_t a, uint32_t b) {
    const auto *left = collisionOf(palette, a);
    const auto *right = collisionOf(palette, b);
    if (!left || !right) return left == right;
    return left->shape == right->shape && left->flags == right->flags && left->shape >= 0;
}

std::optional<std::pair<float, int>> rayBox(const MotionVector &from, const MotionVector &delta,
                                            const CollisionBox &box) {
    const float origin[]{from.x, from.y, from.z};
    const float direction[]{delta.x, delta.y, delta.z};
    const float low[]{box.minX, box.minY, box.minZ};
    const float high[]{box.maxX, box.maxY, box.maxZ};
    const int faces[]{4, 0, 2};
    float entry = 0.0f;
    float exit = 1.0f;
    int face = 1;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1.0e-7f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) {
                return std::nullopt;
            }
            continue;
        }
        const float a = (low[axis] - origin[axis]) / direction[axis];
        const float b = (high[axis] - origin[axis]) / direction[axis];
        if (std::min(a, b) > entry) {
            entry = std::min(a, b);
            face = faces[axis] + (direction[axis] < 0.0f ? 1 : 0);
        }
        exit = std::min(exit, std::max(a, b));
        if (entry > exit) {
            return std::nullopt;
        }
    }
    return std::make_pair(entry, face);
}

}

NavigationWorld::NavigationWorld(const BlockWorld &blocks) : blocks_(blocks) {
}

void NavigationWorld::beginWatch() const {
    watched_.clear();
    clearableFromY_ = std::numeric_limits<int>::max();
    watching_ = true;
}

void NavigationWorld::endWatch() const {
    watching_ = false;
}

BlockLookup NavigationWorld::read(int x, int y, int z, size_t layer) const {
    auto value = blocks_.blockAt(x, y, z, layer);
    if (watching_ && layer < 2) {
        const int cx = x >> 4;
        const int cz = z >> 4;
        const uint64_t columnKey = (uint64_t(uint32_t(cx)) << 32) | uint32_t(cz);
        auto [found, inserted] = watched_.try_emplace(columnKey);
        auto &column = found->second;
        if (inserted) {
            column.x = cx;
            column.z = cz;
            column.revision = blocks_.columnRevision(cx, cz);
        }
        const uint64_t cellKey =
            (uint64_t(uint32_t(y)) << 9) | (uint64_t(x & 15) << 5) | (uint64_t(z & 15) << 1) | layer;
        column.cells.emplace(cellKey, value.result == BlockLookupResult::NotLoaded
                                          ? std::nullopt
                                          : std::optional<uint32_t>(value.networkId));
    }
    return value;
}

bool NavigationWorld::changed() const {
    for (auto &[key, column] : watched_) {
        const auto revision = blocks_.columnRevision(column.x, column.z);
        if (revision == column.revision) {
            continue;
        }
        for (const auto &[cell, value] : column.cells) {
            const int x = column.x * 16 + int((cell >> 5) & 15);
            const int z = column.z * 16 + int((cell >> 1) & 15);
            const int y = static_cast<int32_t>(uint32_t(cell >> 9));
            const auto now = blocks_.networkId(x, y, z, size_t(cell & 1));
            if (now == value) {
                continue;
            }
            if (now && value && sameCollision(blocks_.palette(), *value, *now)) {
                continue;
            }
            if (air({x, y, z})) {
                const auto *old = value ? blocks_.palette().state(*value) : nullptr;
                if (y >= clearableFromY_ || (old && old->name.find("leaves") != std::string::npos)) {
                    continue;
                }
            }
            return true;
        }
        column.revision = revision;
    }
    return false;
}

void NavigationWorld::watchRoute(const MotionVector &start, const std::vector<PathStep> &path, size_t first) const {
    beginWatch();
    auto from = start;
    int floorY = int(std::floor(start.y));
    for (size_t index = first; index < std::min(path.size(), first + 3); ++index) {
        const auto to = path[index].destination;
        floorY = std::min(floorY, int(std::floor(to.y)));
        for (int x = int(std::floor(std::min(from.x, to.x))) - 1; x <= int(std::floor(std::max(from.x, to.x))) + 1;
             ++x) {
            for (int z = int(std::floor(std::min(from.z, to.z))) - 1; z <= int(std::floor(std::max(from.z, to.z))) + 1;
                 ++z) {
                for (int y = int(std::floor(std::min(from.y, to.y))) - 2;
                     y <= int(std::ceil(std::max(from.y, to.y))) + 3; ++y) {
                    read(x, y, z, 0);
                    read(x, y, z, 1);
                }
            }
        }
        for (const auto &action : path[index].actions) {
            read(action.block.x, action.block.y, action.block.z, 0);
            read(action.block.x, action.block.y, action.block.z, 1);
        }
        from = to;
    }
    endWatch();
    clearableFromY_ = floorY;
}

uint64_t NavigationWorld::revision() const {
    return blocks_.revision();
}
int NavigationWorld::minimumY() const {
    return blocks_.heightRange(blocks_.dimension()).minimumY();
}
int NavigationWorld::maximumY() const {
    return blocks_.heightRange(blocks_.dimension()).maximumY();
}

bool NavigationWorld::known(const BlockPos &p) const {
    if (p.y < minimumY() || p.y > maximumY()) {
        return false;
    }
    for (size_t layer = 0; layer < 2; ++layer) {
        const auto value = read(p.x, p.y, p.z, layer);
        if (!value.found()) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> NavigationWorld::blockName(const BlockPos &block) const {
    const auto value = read(block.x, block.y, block.z);
    return value.found() ? std::optional<std::string>{value.state->name} : std::nullopt;
}

bool NavigationWorld::air(const BlockPos &p, const PathChanges &changes) const {
    for (auto i = changes.rbegin(); i != changes.rend(); ++i) {
        if (i->block == p) {
            return !i->solid && isAir(read(p.x, p.y, p.z, 1));
        }
    }
    return isAir(read(p.x, p.y, p.z)) && isAir(read(p.x, p.y, p.z, 1));
}

bool NavigationWorld::breakable(const BlockPos &block) const {
    if (!known(block) || dangerous(block)) {
        return false;
    }
    const auto value = read(block.x, block.y, block.z);
    return value.found() && BlockHardnessTable::shared().find(value.state->name).hardness >= 0.0f;
}

bool NavigationWorld::dangerous(const BlockPos &p) const {
    for (size_t layer = 0; layer < 2; ++layer) {
        const auto value = read(p.x, p.y, p.z, layer);
        if (!value.found()) {
            return true;
        }
        for (const char *part : {"lava", "fire", "magma", "cactus", "sweet_berry", "powder_snow", "wither_rose"}) {
            if (value.state->name.find(part) != std::string::npos) {
                return true;
            }
        }
    }
    return false;
}

MotionCell NavigationWorld::cell(int x, int y, int z, const PathChanges &changes, bool &unknown) const {
    const auto &table = BlockCollisions::shared();
    auto resolve = [&](size_t layer) -> const CollisionState * {
        const auto value = read(x, y, z, layer);
        if (!value.found()) {
            unknown = true;
            return table.fullBlock();
        }
        if (isAir(value)) {
            return nullptr;
        }
        const auto state = table.find(value.state->hash);
        return state ? state : table.fullBlock();
    };
    for (auto i = changes.rbegin(); i != changes.rend(); ++i) {
        if (i->block == BlockPos{x, y, z}) {
            return {i->solid ? table.fullBlock() : resolve(1), nullptr};
        }
    }
    return {resolve(0), resolve(1)};
}

std::vector<CollisionBox> NavigationWorld::boxes(const BlockPos &p, const PathChanges &changes) const {
    bool unknown = false;
    auto lookup = [&](int x, int y, int z) {
        return cell(x, y, z, changes, unknown).primary;
    };
    std::vector<CollisionBox> result;
    const auto value = cell(p.x, p.y, p.z, changes, unknown);
    for (const auto state : {value.primary, value.extra}) {
        if (state) {
            BlockCollisions::shared().boxes(*state, p.x, p.y, p.z, lookup, result);
        }
    }
    return result;
}

bool NavigationWorld::water(const MotionVector &p, const PathChanges &changes) const {
    bool unknown = false;
    const auto at = cellOf(p);
    const auto value = cell(at.x, at.y, at.z, changes, unknown);
    if (unknown) {
        return false;
    }
    for (const auto state : {value.primary, value.extra}) {
        if (!state) {
            continue;
        }
        const auto &name = BlockCollisions::shared().name(*state);
        if (name == "bubble_column") {
            return true;
        }
        if (name == "water" || name == "flowing_water") {
            const int depth = std::max(0, int(state->face));
            const float surface = depth >= 8 ? 1.0f : float(9 - depth) / 9.0f;
            if (p.y < float(at.y) + surface) {
                return true;
            }
        }
    }
    return false;
}

bool NavigationWorld::climbable(const MotionVector &p, const PathChanges &changes) const {
    bool unknown = false;
    const auto at = cellOf(p);
    const auto value = cell(at.x, at.y, at.z, changes, unknown);
    for (const auto state : {value.primary, value.extra}) {
        if (state && (state->flags & CollisionClimbable)) {
            return true;
        }
    }
    return false;
}

bool NavigationWorld::safe(const MotionVector &feet, bool sneak, const PathChanges &) const {
    const auto box = body(feet, sneak);
    if (!motion::boundedQuery(box) || feet.y < minimumY() || box.maxY > maximumY() + 1.0f) {
        return false;
    }
    for (int x = int(std::floor(box.minX)); x <= int(std::floor(box.maxX)); ++x) {
        for (int z = int(std::floor(box.minZ)); z <= int(std::floor(box.maxZ)); ++z) {
            for (int y = int(std::floor(feet.y - 0.001f)); y <= int(std::floor(box.maxY)); ++y) {
                const BlockPos p{x, y, z};
                if (!known(p) || dangerous(p)) {
                    return false;
                }
            }
        }
    }
    return true;
}

std::vector<BlockPos> NavigationWorld::blockers(const MotionVector &feet, bool sneak,
                                                const PathChanges &changes) const {
    std::vector<BlockPos> result;
    const auto box = body(feet, sneak);
    if (!motion::boundedQuery(box)) {
        return result;
    }
    for (int x = int(std::floor(box.minX)); x <= int(std::floor(box.maxX)); ++x) {
        for (int z = int(std::floor(box.minZ)); z <= int(std::floor(box.maxZ)); ++z) {
            for (int y = int(std::floor(box.minY)) - 1; y <= int(std::floor(box.maxY)); ++y) {
                const BlockPos p{x, y, z};
                for (const auto &shape : boxes(p, changes)) {
                    if (shape.intersects(box)) {
                        result.push_back(p);
                        break;
                    }
                }
            }
        }
    }
    return result;
}

bool NavigationWorld::clear(const MotionVector &feet, bool sneak, const PathChanges &changes) const {
    return safe(feet, sneak, changes) && blockers(feet, sneak, changes).empty();
}

bool NavigationWorld::supported(const MotionVector &feet, const PathChanges &changes) const {
    auto probe = body(feet, false);
    probe.minY = feet.y - 0.01f;
    probe.maxY = feet.y;
    for (int x = int(std::floor(probe.minX)); x <= int(std::floor(probe.maxX)); ++x) {
        for (int z = int(std::floor(probe.minZ)); z <= int(std::floor(probe.maxZ)); ++z) {
            for (int y = int(std::floor(feet.y)) - 2; y <= int(std::floor(feet.y)); ++y) {
                if (!known({x, y, z})) {
                    continue;
                }
                for (const auto &shape : boxes({x, y, z}, changes)) {
                    if (probe.intersects(shape)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

std::vector<float> NavigationWorld::surfaces(int x, int z, float low, float high, const PathChanges &changes) const {
    std::vector<float> result;
    const int first = std::max(minimumY(), int(std::floor(low)) - 2);
    const int last = std::min(maximumY(), int(std::ceil(high)));
    for (int y = first; y <= last; ++y) {
        if (!known({x, y, z}) || dangerous({x, y, z})) {
            continue;
        }
        for (const auto &box : boxes({x, y, z}, changes)) {
            if (box.maxY >= low && box.maxY <= high && box.minX < x + 0.8f && box.maxX > x + 0.2f &&
                box.minZ < z + 0.8f && box.maxZ > z + 0.2f) {
                result.push_back(box.maxY);
            }
        }
        if (water({x + 0.5f, y + 0.5f, z + 0.5f}, changes) || climbable({x + 0.5f, float(y), z + 0.5f}, changes)) {
            if (float(y) >= low && float(y) <= high) {
                result.push_back(float(y));
            }
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

std::optional<BlockAim> NavigationWorld::aim(const MotionVector &eye, const BlockPos &target,
                                             const PathChanges &changes) const {
    if (!known(target)) {
        return std::nullopt;
    }
    for (const auto &shape : boxes(target, changes)) {
        const MotionVector center{(shape.minX + shape.maxX) * 0.5f, (shape.minY + shape.maxY) * 0.5f,
                                  (shape.minZ + shape.maxZ) * 0.5f};
        const auto delta = center - eye;
        const float distance = std::sqrt(delta.lengthSquared());
        if (distance > 5.7f || distance < 1.0e-5f) {
            continue;
        }
        const auto hit = rayBox(eye, delta, shape);
        if (!hit) {
            continue;
        }
        bool blocked = false;
        for (int x = int(std::floor(std::min(eye.x, center.x))); x <= int(std::floor(std::max(eye.x, center.x))); ++x) {
            for (int z = int(std::floor(std::min(eye.z, center.z))); z <= int(std::floor(std::max(eye.z, center.z)));
                 ++z) {
                for (int y = int(std::floor(std::min(eye.y, center.y))) - 1;
                     y <= int(std::floor(std::max(eye.y, center.y))); ++y) {
                    const BlockPos p{x, y, z};
                    if (p == target) {
                        continue;
                    }
                    if (!known(p)) {
                        blocked = true;
                        continue;
                    }
                    for (const auto &other : boxes(p, changes)) {
                        const auto entry = rayBox(eye, delta, other);
                        if (entry && entry->first < hit->first - 1.0e-5f) {
                            blocked = true;
                        }
                    }
                }
            }
        }
        if (!blocked) {
            return BlockAim{target, eye + delta.scaled(hit->first), hit->second, distance * hit->first,
                            eye + delta.scaled(hit->first)};
        }
    }
    return std::nullopt;
}

std::optional<BlockAim> NavigationWorld::placement(const MotionVector &eye, const BlockPos &target,
                                                   const PathChanges &changes) const {
    if (!air(target, changes) || !known(target)) {
        return std::nullopt;
    }
    for (int face = 0; face < 6; ++face) {
        const auto offset = kFaces[size_t(face)];
        const BlockPos against{target.x - offset.x, target.y - offset.y, target.z - offset.z};
        const auto hit = aim(eye, against, changes);
        if (hit && hit->face == face && !dangerous(against)) {
            return hit;
        }
    }
    const MotionVector feet{eye.x, eye.y - kPlayerEyeHeight, eye.z};
    const MotionVector look{target.x + 0.5f, target.y + 0.5f, target.z + 0.5f};
    const auto delta = look - eye;
    const float distance = std::sqrt(delta.lengthSquared());
    if (distance < 1.0e-5f || distance > 5.7f) {
        return std::nullopt;
    }
    const CollisionBox destination{float(target.x), float(target.y), float(target.z),
                                   target.x + 1.0f, target.y + 1.0f, target.z + 1.0f};
    const auto entry = rayBox(eye, delta, destination);
    if (!entry) {
        return std::nullopt;
    }
    for (int face = 2; face < 6; ++face) {
        const auto offset = kFaces[size_t(face)];
        const BlockPos against{target.x - offset.x, target.y, target.z - offset.z};
        if (against.y != int(std::floor(feet.y - 0.01f)) || feet.x + 0.3f <= against.x ||
            feet.x - 0.3f >= against.x + 1.0f || feet.z + 0.3f <= against.z || feet.z - 0.3f >= against.z + 1.0f) {
            continue;
        }
        if (!known(against) || dangerous(against) || air(against, changes) || boxes(against, changes).empty()) {
            continue;
        }
        if ((offset.x * delta.x + offset.z * delta.z) / distance < 0.1f) {
            continue;
        }
        bool obstructed = false;
        for (int x = int(std::floor(std::min(eye.x, look.x))); x <= int(std::floor(std::max(eye.x, look.x))); ++x) {
            for (int y = int(std::floor(std::min(eye.y, look.y))) - 1; y <= int(std::floor(std::max(eye.y, look.y)));
                 ++y) {
                for (int z = int(std::floor(std::min(eye.z, look.z))); z <= int(std::floor(std::max(eye.z, look.z)));
                     ++z) {
                    if (!known({x, y, z})) {
                        obstructed = true;
                        continue;
                    }
                    for (const auto &box : boxes({x, y, z}, changes)) {
                        const auto hit = rayBox(eye, delta, box);
                        if (hit && hit->first <= entry->first) {
                            obstructed = true;
                        }
                    }
                }
            }
        }
        if (!obstructed) {
            return BlockAim{against,
                            {against.x + 0.5f + offset.x * 0.5f, against.y + 0.5f, against.z + 0.5f + offset.z * 0.5f},
                            face,
                            distance,
                            look};
        }
    }
    return std::nullopt;
}

bool NavigationWorld::simulate(MovementSimulator &simulator, const MotionInput &input, MotionTick &tick,
                               const PathChanges &changes) const {
    MovementSimulator next = simulator;
    bool unknown = false;
    tick = next.step(input, [&](int x, int y, int z) {
        return cell(x, y, z, changes, unknown);
    });
    if (unknown || !safe(tick.position, tick.sneaking, changes)) {
        return false;
    }
    const float networkEyeY = tick.position.y + kPlayerEyeHeight;
    next.anchor({tick.position.x, networkEyeY - kPlayerEyeHeight, tick.position.z});
    simulator = std::move(next);
    return true;
}

}
