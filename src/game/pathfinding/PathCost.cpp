#include "solar/game/pathfinding/PathCost.h"

#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/PlayerState.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int kEfficiency = 15;
constexpr int kAquaAffinity = 8;
constexpr int kDepthStrider = 7;
constexpr int kSoulSpeed = 36;
constexpr int kSwiftSneak = 37;
constexpr int kHaste = 3;
constexpr int kMiningFatigue = 4;
constexpr int kConduitPower = 26;
constexpr int kSurvival = 0;
constexpr int kCreative = 1;
constexpr double kMaximumBreakDuration = 1000000.0;

const std::initializer_list<const char *> kUnstableParts = {
    "sand", "gravel", "concrete_powder", "anvil",       "dragon_egg", "scaffolding",
    "fire", "magma",  "cactus",          "powder_snow", "tnt"};

bool unstable(const std::string &name) {
    for (const char *part : kUnstableParts) {
        if (name.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool fullCube(const BlockState &state) {
    const auto &table = BlockCollisions::shared();
    const auto *collision = table.find(state.hash);
    if (collision == nullptr || collision->shape < 0 ||
        (collision->flags & (CollisionLiquid | CollisionStairs | CollisionClimbable)) != 0) {
        return false;
    }
    std::vector<CollisionBox> shapes;
    table.boxes(
        *collision, 0, 0, 0,
        [](int, int, int) -> const CollisionState * {
            return nullptr;
        },
        shapes);
    if (shapes.size() != 1) {
        return false;
    }
    const auto &shape = shapes.front();
    return shape.minX == 0.0f && shape.minY == 0.0f && shape.minZ == 0.0f && shape.maxX == 1.0f && shape.maxY == 1.0f &&
           shape.maxZ == 1.0f;
}

}

int enchantmentLevel(const ItemStack &item, int id) {
    if (item.isAir() || !item.mTag.isCompound()) {
        return 0;
    }
    const auto list = item.mTag.get("ench");
    if (!list || !list->isList()) {
        return 0;
    }
    for (const auto &entry : list->getList()) {
        if (!entry.isCompound()) {
            continue;
        }
        const auto key = entry.get("id");
        const auto level = entry.get("lvl");
        if (key && level && key->getType() == Tag::Type::Short && level->getType() == Tag::Type::Short &&
            key->asShort() == id) {
            return std::max(0, int(level->asShort()));
        }
    }
    return 0;
}

int effectLevel(const PlayerState &player, int id) {
    const auto found = player.effects.find(id);
    if (found == player.effects.end() || found->second.durationTicks == 0) {
        return 0;
    }
    return std::clamp(found->second.amplifier + 1, 0, 255);
}

PathCost::PathCost(const BlockWorld &blocks, const NavigationWorld &terrain, const Inventory &inventory,
                   const PlayerState &player)
    : blocks_(blocks), terrain_(terrain), inventory_(inventory), player_(player) {
}

MiningConditions PathCost::conditions(const ItemStack &item, const MotionVector &feet, bool grounded) const {
    MiningConditions result;
    result.heldItem = itemIdentifier(item);
    if (toolKindOf(result.heldItem) != ToolKind::None) {
        result.efficiency = enchantmentLevel(item, kEfficiency);
    }
    result.haste = effectLevel(player_, kHaste);
    result.miningFatigue = effectLevel(player_, kMiningFatigue);
    result.conduitPower = effectLevel(player_, kConduitPower);
    result.onGround = grounded;
    result.underwater = terrain_.water({feet.x, feet.y + kPlayerEyeHeight, feet.z});
    result.aquaAffinity = enchantmentLevel(inventory_.item({ContainerKind::Armor, 0}), kAquaAffinity) > 0;
    return result;
}

std::optional<PathAction> PathCost::breaking(const BlockPos &block, const MotionVector &feet, bool grounded,
                                             MiningToolPolicy policy) const {
    const auto value = blocks_.blockAt(block.x, block.y, block.z);
    if (!value.found() || !terrain_.known(block) || terrain_.dangerous(block) ||
        (player_.gameMode != kSurvival && player_.gameMode != kCreative)) {
        return std::nullopt;
    }
    const auto &name = value.state->name;
    const auto rateFor = [&](const ItemStack &item) {
        if (!item.isAir() && item.mCount <= 0) {
            return 0.0f;
        }
        if (policy != MiningToolPolicy::Any &&
            (!canHarvestBlock(name, itemIdentifier(item)) ||
             (policy == MiningToolPolicy::HarvestWithoutSilkTouch && enchantmentLevel(item, 16) > 0))) {
            return 0.0f;
        }
        const auto facts = conditions(item, feet, grounded);
        const float rate = player_.gameMode == kCreative ? (preventsCreativeBreaking(facts.heldItem) ? 0.0f : 1.0f)
                                                         : destroyProgressPerTick(name, facts);
        return std::isfinite(rate) && rate > 0.0f ? rate : 0.0f;
    };
    float best = rateFor(inventory_.heldItem());
    int slot = inventory_.selectedSlot();
    for (int index = 0; index < Inventory::kInventorySize; ++index) {
        const auto &item = inventory_.item({ContainerKind::Inventory, index});
        if (!item.isAir() && (item.mCount <= 0 || toolKindOf(itemIdentifier(item)) == ToolKind::None)) {
            continue;
        }
        const float rate = rateFor(item);
        if (rate > best) {
            best = rate;
            slot = index;
        }
    }
    if (slot < 0 || best <= 0.0f) {
        return std::nullopt;
    }
    const double duration = std::ceil(1.0 / double(best));
    if (duration > kMaximumBreakDuration) {
        return std::nullopt;
    }
    return PathAction{PathActionKind::Break,
                      block,
                      itemIdentifier(inventory_.item({ContainerKind::Inventory, slot})),
                      slot,
                      best >= 1.0f ? 1 : int(duration) + 1,
                      kDestroyDelayTicks};
}

PathMaterial PathCost::material(const std::vector<std::string> &allowed) const {
    PathMaterial result;
    for (int index = 0; index < Inventory::kInventorySize; ++index) {
        const auto &item = inventory_.item({ContainerKind::Inventory, index});
        if (item.isAir() || item.mCount <= 0 || !item.mBlockDefinition) {
            continue;
        }
        const auto name = itemIdentifier(item);
        if (!allowed.empty() && std::find(allowed.begin(), allowed.end(), name) == allowed.end()) {
            continue;
        }
        const auto *state = blocks_.palette().state(static_cast<uint32_t>(item.mBlockDefinition->getRuntimeId()));
        if (state == nullptr || state->name != name || unstable(name) || !fullCube(*state)) {
            continue;
        }
        const int count = inventory_.count(name);
        if (count > result.count) {
            result = {name, count};
        }
    }
    return result;
}

MotionInput PathCost::equipment() const {
    MotionInput input;
    const auto &boots = inventory_.item({ContainerKind::Armor, 3});
    input.depthStrider = enchantmentLevel(boots, kDepthStrider);
    input.soulSpeed = enchantmentLevel(boots, kSoulSpeed);
    input.swiftSneak = enchantmentLevel(inventory_.item({ContainerKind::Armor, 2}), kSwiftSneak);
    return input;
}

}
