#pragma once

#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Explosion.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/PlayerRotation.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"

#include "Protocol/Types/StartGameTypes.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace solar::explosive {

using Clock = std::chrono::steady_clock;
inline constexpr std::chrono::milliseconds kActionDelay{150};

inline double distanceSquared(const CombatVec &a, const CombatVec &b) {
    const auto delta = a - b;
    return delta.dot(delta);
}

inline CombatVec centre(const BlockPos &block) {
    return {block.x + 0.5, block.y + 0.5, block.z + 0.5};
}

inline CombatVec eye(ModuleContext &context) {
    return toCombatVec(context.world().player().position);
}

inline bool activePlayer(ModuleContext &context) {
    const auto &player = context.world().player();
    return player.initialized && std::isfinite(player.health) && player.health > 0.0f &&
           player.gameMode != static_cast<int>(GameType::Spectator) &&
           player.gameMode != static_cast<int>(GameType::SurvivalViewer) &&
           player.gameMode != static_cast<int>(GameType::CreativeViewer) && std::isfinite(player.position.x) &&
           std::isfinite(player.position.y) && std::isfinite(player.position.z) &&
           std::abs(player.position.x) <= 30000000.0 && std::abs(player.position.y) <= 30000000.0 &&
           std::abs(player.position.z) <= 30000000.0;
}

inline bool air(const BlockLookup &block) {
    return block.found() && (block.state->name == "minecraft:air" || block.state->name == "minecraft:cave_air" ||
                             block.state->name == "minecraft:void_air");
}

inline std::chrono::milliseconds confirmationTimeout(ModuleContext &context) {
    return std::chrono::milliseconds{std::clamp(context.pingMs(), 0, 1500) * 3 + 1000};
}

inline ExplosionBox body(const CombatVec &feet, double width, double height) {
    width = std::isfinite(width) && width > 0.0 ? std::min(width, 4.0) : kDefaultEntityWidth;
    height = std::isfinite(height) && height > 0.0 ? std::min(height, 8.0) : kDefaultEntityHeight;
    return {{feet.x - width / 2.0, feet.y, feet.z - width / 2.0},
            {feet.x + width / 2.0, feet.y + height, feet.z + width / 2.0}};
}

inline bool intersects(const ExplosionBox &a, const ExplosionBox &b) {
    constexpr double epsilon = 1.0e-5;
    return a.max.x > b.min.x + epsilon && a.min.x < b.max.x - epsilon && a.max.y > b.min.y + epsilon &&
           a.min.y < b.max.y - epsilon && a.max.z > b.min.z + epsilon && a.min.z < b.max.z - epsilon;
}

inline bool occupied(ModuleContext &context, const ExplosionBox &volume) {
    if (intersects(volume, body(toCombatVec(context.world().player().feetPosition()), kDefaultEntityWidth,
                                kDefaultEntityHeight))) {
        return true;
    }
    for (const auto &[id, entity] : context.world().entities()) {
        if (id == context.world().player().runtimeId || isDead(entity)) {
            continue;
        }
        const bool crystal =
            entity.identifier == "minecraft:ender_crystal" || entity.identifier == "minecraft:end_crystal";
        if (intersects(volume, body(toCombatVec(entity.feetPosition()), crystal ? 2.0 : entity.width,
                                    crystal ? 2.0 : entity.height))) {
            return true;
        }
    }
    return false;
}

inline ExplosionBox blockVolume(const BlockPos &block, double height = 1.0) {
    return {{static_cast<double>(block.x), static_cast<double>(block.y), static_cast<double>(block.z)},
            {block.x + 1.0, block.y + height, block.z + 1.0}};
}

inline std::vector<const Entity *> targets(ModuleContext &context, double radius, bool mobs = false) {
    std::vector<const Entity *> result;
    for (const auto &[id, entity] : context.world().entities()) {
        if (id == context.world().player().runtimeId || isDead(entity) || isNonCombatant(entity.identifier) ||
            entity.identifier == "minecraft:ender_crystal" || entity.identifier == "minecraft:end_crystal") {
            continue;
        }
        if ((!entity.isPlayer() && !mobs) || (entity.isPlayer() && context.friends().contains(entity))) {
            continue;
        }
        if (distanceSquared(eye(context), toCombatVec(entity.feetPosition())) <= radius * radius) {
            result.push_back(&entity);
        }
    }
    std::sort(result.begin(), result.end(), [&](const Entity *a, const Entity *b) {
        const auto da = distanceSquared(eye(context), toCombatVec(a->feetPosition()));
        const auto db = distanceSquared(eye(context), toCombatVec(b->feetPosition()));
        return da != db ? da < db : a->runtimeId < b->runtimeId;
    });
    if (result.size() > 16) {
        result.resize(16);
    }
    return result;
}

struct BlastScore {
    double target = 0.0;
    double self = 0.0;

    double value(bool safe) const {
        return safe ? target - self : target;
    }
};

inline BlastScore score(ModuleContext &context, const CombatVec &origin, double radius,
                        const std::vector<const Entity *> &targets, const std::optional<BlockPos> &ignored = {}) {
    BlastScore result;
    for (const auto *target : targets) {
        const auto box = body(toCombatVec(target->feetPosition()), target->width, target->height);
        const auto middle = (box.min + box.max) * 0.5;
        result.target = std::max(result.target, explosionDamage(context, origin, middle, box, radius, ignored));
    }
    if (result.target > 0.0) {
        const auto box =
            body(toCombatVec(context.world().player().feetPosition()), kDefaultEntityWidth, kDefaultEntityHeight);
        result.self = explosionDamage(context, origin, (box.min + box.max) * 0.5, box, radius, ignored);
    }
    return result;
}

inline bool worthwhile(ModuleContext &context, const BlastScore &score, bool safe) {
    return score.target > 0.0 &&
           (!safe || (score.target > score.self + 1.0 && score.self + 1.0 < context.world().player().health));
}

inline std::optional<int> item(ModuleContext &context, const std::string &name, bool fromInventory = false) {
    auto &inventory = context.inventory();
    if (inventory.pending()) {
        return std::nullopt;
    }
    const auto matches = [&name](const ItemStack &stack) {
        return itemIdentifier(stack) == name;
    };
    if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, matches)) {
        return slot;
    }
    if (fromInventory) {
        const auto source = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, matches);
        const auto destination = inventory.emptyHotbarSlot();
        if (source && destination) {
            inventory.moveToHotbar(*source, *destination);
        }
    }
    return std::nullopt;
}

inline bool reachable(ModuleContext &context, const CombatVec &point, double range) {
    return distanceSquared(eye(context), point) <= range * range;
}

inline std::optional<BlockSupport> interaction(ModuleContext &context, const BlockPos &block, double range, bool los) {
    const auto lookup = context.blocks().blockAt(block.x, block.y, block.z);
    if (!lookup.found()) {
        return std::nullopt;
    }
    constexpr std::array<std::array<int, 3>, 6> normals{
        {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}}};
    std::optional<BlockSupport> best;
    double nearest = range * range;
    for (int face = 0; face < 6; ++face) {
        const auto &normal = normals[face];
        const Vector3f clicked{0.5f + normal[0] * 0.5f, 0.5f + normal[1] * 0.5f, 0.5f + normal[2] * 0.5f};
        const auto point = centre(block) + CombatVec{normal[0] * 0.501, normal[1] * 0.501, normal[2] * 0.501};
        const double distance = distanceSquared(eye(context), point);
        if (distance <= nearest && (!los || explosionPathClear(context, eye(context), point))) {
            best = BlockSupport{block, face, clicked, lookup.state, lookup.networkId};
            nearest = distance;
        }
    }
    return best;
}

inline std::optional<BlockSupport> support(ModuleContext &context, const BlockPos &block, double range, bool los) {
    const auto height = context.blocks().heightRange(context.world().player().dimensionId);
    if (block.y < height.minimumY() || block.y > height.maximumY()) {
        return std::nullopt;
    }
    if (!air(context.blocks().blockAt(block.x, block.y, block.z)) || occupied(context, blockVolume(block))) {
        return std::nullopt;
    }
    const NavigationWorld terrain(context.blocks());
    return findSupport(context.blocks(), block, [&](const BlockSupport &candidate) {
        const auto point = toCombatVec(candidate.point());
        const auto direction = centre(block) - point;
        const auto &name = candidate.state->name;
        if (name == "minecraft:respawn_anchor" || name == "minecraft:crafting_table" || name == "minecraft:lever" ||
            name == "minecraft:barrel" || name == "minecraft:brewing_stand" || name == "minecraft:enchanting_table" ||
            name == "minecraft:bed" || name == "minecraft:lectern" || name == "minecraft:decorated_pot" ||
            name == "minecraft:noteblock" || name == "minecraft:daylight_detector" ||
            name.find("chest") != std::string::npos || name.find("shulker_box") != std::string::npos ||
            name.find("furnace") != std::string::npos || name.find("door") != std::string::npos ||
            name.find("button") != std::string::npos || name.find("anvil") != std::string::npos ||
            name.find("fence_gate") != std::string::npos || name.find("repeater") != std::string::npos ||
            name.find("comparator") != std::string::npos) {
            return false;
        }
        const auto boxes = terrain.boxes(candidate.position);
        const bool onSurface = std::any_of(boxes.begin(), boxes.end(), [&](const CollisionBox &box) {
            constexpr double epsilon = 1.0e-5;
            return point.x >= box.minX - epsilon && point.x <= box.maxX + epsilon && point.y >= box.minY - epsilon &&
                   point.y <= box.maxY + epsilon && point.z >= box.minZ - epsilon && point.z <= box.maxZ + epsilon;
        });
        return onSurface && reachable(context, point, range) &&
               (!los || explosionPathClear(context, eye(context), point + direction * 0.002));
    });
}

inline bool click(ModuleContext &context, int slot, const BlockSupport &support, const std::string &expected = {}) {
    auto &inventory = context.inventory();
    const int original = inventory.selectedSlot();
    if (inventory.pending() || slot < 0 || slot >= Inventory::kHotbarSize || original < 0 ||
        original >= Inventory::kHotbarSize) {
        return false;
    }
    const auto held = inventory.item({ContainerKind::Inventory, slot});
    if (!expected.empty() && (held.isAir() || held.mCount <= 0 || itemIdentifier(held) != expected)) {
        return false;
    }
    if (slot != original && !inventory.equip(slot, false)) {
        return false;
    }
    context.sendToServer(placeTransaction(support, slot, held, context.world().player().position));
    if (slot != original) {
        inventory.equip(original, false);
    }
    context.automation().lastPlace = Clock::now();
    return true;
}

class Rotation {
public:
    bool prepare(ModuleContext &context, const std::string &owner, const CombatVec &point, const std::string &mode) {
        auto &state = context.automation();
        const auto now = Clock::now();
        if (!state.explosiveOwner.empty() && state.explosiveOwner != owner && state.explosiveLeaseUntil > now) {
            return false;
        }
        if (state.explosiveOwner != owner || state.explosiveLeaseUntil <= now) {
            point_.reset();
            ready_ = false;
            applied_ = 0;
        }
        state.explosiveOwner = owner;
        state.explosiveLeaseUntil = now + std::chrono::milliseconds{500};
        if (mode == ServerAim::kOff) {
            return true;
        }
        if (!point_ || distanceSquared(*point_, point) > 0.0025 || mode_ != mode) {
            point_ = point;
            mode_ = mode;
            ready_ = false;
            applied_ = 0;
            if (mode == ServerAim::kClientSide) {
                aim_.face(context, point, mode);
            }
        }
        return ready_;
    }

    bool apply(ModuleContext &context, const std::string &owner, PlayerAuthInputPacket &packet) {
        if (!point_ || context.automation().explosiveOwner != owner ||
            context.automation().explosiveLeaseUntil <= Clock::now()) {
            return false;
        }
        const auto [yaw, pitch] = yawPitchTowards(*point_ - toCombatVec(packet.mPosition));
        applyPlayerRotation(packet, yaw, pitch);
        ++applied_;
        ready_ = applied_ >= (mode_ == ServerAim::kPacketSpam ? 2 : 1);
        return true;
    }

    void reset(ModuleContext &context, const std::string &owner) {
        aim_.reset();
        point_.reset();
        ready_ = false;
        applied_ = 0;
        if (context.automation().explosiveOwner == owner) {
            context.automation().explosiveOwner.clear();
            context.automation().explosiveLeaseUntil = {};
        }
    }

private:
    ServerAim aim_;
    std::optional<CombatVec> point_;
    std::string mode_;
    bool ready_ = false;
    int applied_ = 0;
};

}
