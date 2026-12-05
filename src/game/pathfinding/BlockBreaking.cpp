#include "solar/game/pathfinding/BlockBreaking.h"

#include "solar/game/pathfinding/NavigationResources.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <vector>

namespace solar {
namespace {

float fatigueFactor(int level) {
    switch (level) {
    case 0:
        return 1.0f;
    case 1:
        return 0.3f;
    case 2:
        return 0.09f;
    case 3:
        return 0.0027f;
    default:
        return 0.00081f;
    }
}

uint32_t bit(ToolKind tool) {
    return 1u << static_cast<unsigned>(tool);
}
ToolKind kind(std::string_view name) {
    if (name == "pickaxe") {
        return ToolKind::Pickaxe;
    }
    if (name == "axe") {
        return ToolKind::Axe;
    }
    if (name == "shovel") {
        return ToolKind::Shovel;
    }
    if (name == "hoe") {
        return ToolKind::Hoe;
    }
    if (name == "sword") {
        return ToolKind::Sword;
    }
    if (name == "shears") {
        return ToolKind::Shears;
    }
    return ToolKind::None;
}
uint32_t toolSet(const std::string &text) {
    std::istringstream fields(text);
    std::string word;
    uint32_t result = 0;
    while (std::getline(fields, word, ',')) {
        const auto tool = kind(word);
        if (tool != ToolKind::None) {
            result |= bit(tool);
        }
    }
    return result;
}
struct Tool {
    ToolKind kind = ToolKind::None;
    int level = -1;
    float speed = 1.0f;
};
Tool heldTool(const std::string &name) {
    if (name == "minecraft:shears") {
        return {ToolKind::Shears, 0, 1.0f};
    }
    if (name.compare(0, 10, "minecraft:") != 0) {
        return {};
    }
    const auto split = name.find('_', 10);
    if (split == std::string::npos) {
        return {};
    }
    const auto material = name.substr(10, split - 10);
    const auto tool = kind(name.substr(split + 1));
    if (tool == ToolKind::None || tool == ToolKind::Shears) {
        return {};
    }
    if (material == "wooden") {
        return {tool, 0, 2.0f};
    }
    if (material == "golden") {
        return {tool, 0, 12.0f};
    }
    if (material == "stone") {
        return {tool, 1, 4.0f};
    }
    if (material == "copper") {
        return {tool, 1, 5.0f};
    }
    if (material == "iron") {
        return {tool, 2, 6.0f};
    }
    if (material == "diamond") {
        return {tool, 3, 8.0f};
    }
    if (material == "netherite") {
        return {tool, 4, 9.0f};
    }
    return {};
}

}

ToolKind toolKindOf(const std::string &itemName) {
    return heldTool(itemName).kind;
}

bool canHarvestBlock(std::string_view blockName, const std::string &itemName) {
    const auto &block = BlockHardnessTable::shared().find(blockName);
    const auto tool = heldTool(itemName);
    return !block.unresolved && block.hardness >= 0.0f &&
           (block.handHarvest || ((block.harvest & bit(tool.kind)) != 0 && tool.level >= block.level));
}

const BlockHardnessTable &BlockHardnessTable::shared() {
    static const BlockHardnessTable instance;
    return instance;
}
BlockHardnessTable::BlockHardnessTable() {
    const std::string text(reinterpret_cast<const char *>(resources::kBlockBreaking), resources::kBlockBreakingSize);
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string name, effective, harvest, level;
        BlockHardness entry;
        if (!(fields >> name >> entry.hardness >> effective >> harvest >> level)) {
            continue;
        }
        entry.effective = toolSet(effective);
        entry.harvest = toolSet(harvest);
        entry.unresolved = effective == "?" || harvest == "?" || level == "?";
        entry.handHarvest = level == "-";
        if (!entry.unresolved && !entry.handHarvest) {
            entry.level = static_cast<uint8_t>(std::stoi(level));
        }
        byName_.emplace(name, entry);
    }
}
const BlockHardness &BlockHardnessTable::find(std::string_view name) const {
    std::string identifier(name);
    if (identifier.find(':') == std::string::npos) {
        identifier = "minecraft:" + identifier;
    }
    const auto found = byName_.find(identifier);
    return found == byName_.end() ? fallback_ : found->second;
}
float destroyProgressPerTick(std::string_view name, const MiningConditions &conditions) {
    const auto &block = BlockHardnessTable::shared().find(name);
    if (block.hardness < 0.0f) {
        return 0.0f;
    }
    if (block.hardness == 0.0f) {
        return 1.0f;
    }
    const auto tool = heldTool(conditions.heldItem);
    const bool effective = !block.unresolved && (block.effective & bit(tool.kind));
    const bool harvests = !block.unresolved && (block.harvest & bit(tool.kind));
    float speed = 1.0f;
    if (tool.kind == ToolKind::Sword && (name == "minecraft:bamboo" || name == "minecraft:bamboo_sapling")) {
        speed = 30.0f;
    } else if ((tool.kind == ToolKind::Sword || tool.kind == ToolKind::Shears) && effective && harvests) {
        speed = 15.0f;
    } else if (tool.kind == ToolKind::Sword && effective) {
        speed = 1.5f;
    } else if (tool.kind == ToolKind::Shears && effective) {
        speed = 5.0f;
    } else if (effective) {
        speed = tool.speed;
    }
    if (speed > 1.0f && conditions.efficiency > 0) {
        const float level = float(conditions.efficiency);
        speed += level * level + 1.0f;
    }
    const int haste = std::max(conditions.haste, conditions.conduitPower);
    const int fatigue = std::max(0, conditions.miningFatigue);
    speed *= (1.0f + 0.2f * float(haste)) * fatigueFactor(fatigue);
    if (conditions.underwater && !conditions.aquaAffinity) {
        speed /= 5.0f;
    }
    if (!conditions.onGround && !conditions.flying) {
        speed /= 5.0f;
    }
    const bool harvestable = !block.unresolved && (block.handHarvest || (harvests && tool.level >= block.level));
    return speed / block.hardness / (harvestable ? 30.0f : 100.0f);
}
bool preventsCreativeBreaking(std::string_view name) {
    return (name.size() >= 6 && name.substr(name.size() - 6) == "_sword") || name == "minecraft:trident" ||
           name == "minecraft:mace" || name == "minecraft:debug_stick";
}

}
