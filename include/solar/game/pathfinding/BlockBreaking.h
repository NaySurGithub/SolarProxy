#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace solar {

enum class ToolKind : uint8_t {
    None,
    Sword,
    Shovel,
    Pickaxe,
    Axe,
    Shears,
    Hoe,
    Spear,
};

enum class MiningToolPolicy { Any, Harvest, HarvestWithoutSilkTouch };

struct BlockHardness {
    float hardness = -1.0f;
    ToolKind tool = ToolKind::None;
    uint32_t effective = 0;
    uint32_t harvest = 0;
    bool unresolved = false;
    uint8_t level = 0;
    bool handHarvest = true;
};

struct MiningConditions {
    std::string heldItem;
    int32_t efficiency = 0;
    int32_t haste = 0;
    int32_t conduitPower = 0;
    int32_t miningFatigue = 0;
    bool onGround = true;
    bool flying = false;
    bool underwater = false;
    bool aquaAffinity = false;
};

class BlockHardnessTable {
public:
    static const BlockHardnessTable &shared();

    const BlockHardness &find(std::string_view name) const;

private:
    BlockHardnessTable();

    std::unordered_map<std::string, BlockHardness> byName_;
    BlockHardness fallback_;
};

float destroyProgressPerTick(std::string_view blockName, const MiningConditions &conditions);
ToolKind toolKindOf(const std::string &itemName);
bool canHarvestBlock(std::string_view blockName, const std::string &itemName);

bool preventsCreativeBreaking(std::string_view heldItem);

}
