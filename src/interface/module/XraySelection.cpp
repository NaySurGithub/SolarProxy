#include "solar/core/I18n.h"
#include "solar/interface/module/XraySelection.h"

#include "solar/interface/module/Module.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace solar::xray {
namespace {

bool contains(const std::string &value, const char *part) {
    return value.find(part) != std::string::npos;
}

std::string trimmed(const std::string &name) {
    const std::string prefix = "minecraft:";
    return name.compare(0, prefix.size(), prefix) == 0 ? name.substr(prefix.size()) : name;
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool isWater(const std::string &name) {
    return name == "minecraft:water" || name == "minecraft:flowing_water";
}

bool isLava(const std::string &name) {
    return name == "minecraft:lava" || name == "minecraft:flowing_lava";
}

}

const std::vector<PickerBlock> &pickerBlocks() {
    using C = BlockCategory;
    static const std::vector<PickerBlock> kBlocks = {
        {"minecraft:diamond_ore", SOLAR_TEXT("Diamond Ore"), "textures/blocks/diamond_ore", C::Ores},
        {"minecraft:deepslate_diamond_ore", SOLAR_TEXT("Deepslate Diamond"), "textures/blocks/deepslate/deepslate_diamond_ore",
         C::Ores},
        {"minecraft:ancient_debris", SOLAR_TEXT("Ancient Debris"), "textures/blocks/ancient_debris_side", C::Ores},
        {"minecraft:emerald_ore", SOLAR_TEXT("Emerald Ore"), "textures/blocks/emerald_ore", C::Ores},
        {"minecraft:deepslate_emerald_ore", SOLAR_TEXT("Deepslate Emerald"), "textures/blocks/deepslate/deepslate_emerald_ore",
         C::Ores},
        {"minecraft:gold_ore", SOLAR_TEXT("Gold Ore"), "textures/blocks/gold_ore", C::Ores},
        {"minecraft:deepslate_gold_ore", SOLAR_TEXT("Deepslate Gold"), "textures/blocks/deepslate/deepslate_gold_ore", C::Ores},
        {"minecraft:nether_gold_ore", SOLAR_TEXT("Nether Gold"), "textures/blocks/nether_gold_ore", C::Ores},
        {"minecraft:iron_ore", SOLAR_TEXT("Iron Ore"), "textures/blocks/iron_ore", C::Ores},
        {"minecraft:deepslate_iron_ore", SOLAR_TEXT("Deepslate Iron"), "textures/blocks/deepslate/deepslate_iron_ore", C::Ores},
        {"minecraft:redstone_ore", SOLAR_TEXT("Redstone Ore"), "textures/blocks/redstone_ore", C::Ores},
        {"minecraft:deepslate_redstone_ore", SOLAR_TEXT("Deepslate Redstone"), "textures/blocks/deepslate/deepslate_redstone_ore",
         C::Ores},
        {"minecraft:lapis_ore", SOLAR_TEXT("Lapis Ore"), "textures/blocks/lapis_ore", C::Ores},
        {"minecraft:deepslate_lapis_ore", SOLAR_TEXT("Deepslate Lapis"), "textures/blocks/deepslate/deepslate_lapis_ore", C::Ores},
        {"minecraft:copper_ore", SOLAR_TEXT("Copper Ore"), "textures/blocks/copper_ore", C::Ores},
        {"minecraft:deepslate_copper_ore", SOLAR_TEXT("Deepslate Copper"), "textures/blocks/deepslate/deepslate_copper_ore",
         C::Ores},
        {"minecraft:coal_ore", SOLAR_TEXT("Coal Ore"), "textures/blocks/coal_ore", C::Ores},
        {"minecraft:deepslate_coal_ore", SOLAR_TEXT("Deepslate Coal"), "textures/blocks/deepslate/deepslate_coal_ore", C::Ores},
        {"minecraft:quartz_ore", SOLAR_TEXT("Quartz Ore"), "textures/blocks/quartz_ore", C::Ores},

        {"minecraft:chest", SOLAR_TEXT("Chest"), "textures/blocks/chest_front", C::Storage},
        {"minecraft:trapped_chest", SOLAR_TEXT("Trapped Chest"), "textures/blocks/trapped_chest_front", C::Storage},
        {"minecraft:ender_chest", SOLAR_TEXT("Ender Chest"), "textures/blocks/ender_chest_front", C::Storage},
        {"minecraft:barrel", SOLAR_TEXT("Barrel"), "textures/blocks/barrel_side", C::Storage},
        {"minecraft:undyed_shulker_box", SOLAR_TEXT("Shulker Box"), "textures/blocks/shulker_top_undyed", C::Storage},
        {"minecraft:mob_spawner", SOLAR_TEXT("Spawner"), "textures/blocks/mob_spawner", C::Storage},
        {"minecraft:trial_spawner", SOLAR_TEXT("Trial Spawner"), "textures/blocks/trial_spawner_side_inactive", C::Storage},
        {"minecraft:vault", SOLAR_TEXT("Vault"), "textures/blocks/vault_side_off", C::Storage},
        {"minecraft:furnace", SOLAR_TEXT("Furnace"), "textures/blocks/furnace_front_off", C::Storage},
        {"minecraft:blast_furnace", SOLAR_TEXT("Blast Furnace"), "textures/blocks/blast_furnace_front_off", C::Storage},
        {"minecraft:smoker", SOLAR_TEXT("Smoker"), "textures/blocks/smoker_front_off", C::Storage},
        {"minecraft:hopper", SOLAR_TEXT("Hopper"), "textures/blocks/hopper_outside", C::Storage},
        {"minecraft:dispenser", SOLAR_TEXT("Dispenser"), "textures/blocks/dispenser_front_horizontal", C::Storage},
        {"minecraft:dropper", SOLAR_TEXT("Dropper"), "textures/blocks/dropper_front_horizontal", C::Storage},
        {"minecraft:brewing_stand", SOLAR_TEXT("Brewing Stand"), "textures/blocks/brewing_stand", C::Storage},
        {"minecraft:crafting_table", SOLAR_TEXT("Crafting Table"), "textures/blocks/crafting_table_front", C::Storage},
        {"minecraft:enchanting_table", SOLAR_TEXT("Enchanting Table"), "textures/blocks/enchanting_table_side", C::Storage},
        {"minecraft:anvil", SOLAR_TEXT("Anvil"), "textures/blocks/anvil_top_damaged_0", C::Storage},
        {"minecraft:beacon", SOLAR_TEXT("Beacon"), "textures/blocks/beacon", C::Storage},
        {"minecraft:decorated_pot", SOLAR_TEXT("Decorated Pot"), "textures/blocks/decorated_pot_side", C::Storage},
        {"minecraft:bee_nest", SOLAR_TEXT("Bee Nest"), "textures/blocks/bee_nest_front", C::Storage},

        {"minecraft:water", SOLAR_TEXT("Water"), "textures/items/bucket_water", C::Other},
        {"minecraft:lava", SOLAR_TEXT("Lava"), "textures/items/bucket_lava", C::Other},
        {"minecraft:obsidian", SOLAR_TEXT("Obsidian"), "textures/blocks/obsidian", C::Other},
        {"minecraft:crying_obsidian", SOLAR_TEXT("Crying Obsidian"), "textures/blocks/crying_obsidian", C::Other},
        {"minecraft:amethyst_block", SOLAR_TEXT("Amethyst"), "textures/blocks/amethyst_block", C::Other},
        {"minecraft:budding_amethyst", SOLAR_TEXT("Budding Amethyst"), "textures/blocks/budding_amethyst", C::Other},
        {"minecraft:end_portal_frame", SOLAR_TEXT("Portal Frame"), "textures/blocks/endframe_side", C::Other},
        {"minecraft:end_gateway", SOLAR_TEXT("End Gateway"), "textures/blocks/end_gateway", C::Other},
        {"minecraft:tnt", SOLAR_TEXT("TNT"), "textures/blocks/tnt_side", C::Other},
        {"minecraft:bookshelf", SOLAR_TEXT("Bookshelf"), "textures/blocks/bookshelf", C::Other},
        {"minecraft:sculk_shrieker", SOLAR_TEXT("Sculk Shrieker"), "textures/blocks/sculk_shrieker_side", C::Other},
        {"minecraft:sculk_catalyst", SOLAR_TEXT("Sculk Catalyst"), "textures/blocks/sculk_catalyst_side", C::Other},
        {"minecraft:reinforced_deepslate", SOLAR_TEXT("Reinforced Deepslate"), "textures/blocks/reinforced_deepslate_side",
         C::Other},
        {"minecraft:respawn_anchor", SOLAR_TEXT("Respawn Anchor"), "textures/blocks/respawn_anchor_side0", C::Other},
        {"minecraft:lodestone", SOLAR_TEXT("Lodestone"), "textures/blocks/lodestone_side", C::Other},
        {"minecraft:diamond_block", SOLAR_TEXT("Diamond Block"), "textures/blocks/diamond_block", C::Other},
        {"minecraft:emerald_block", SOLAR_TEXT("Emerald Block"), "textures/blocks/emerald_block", C::Other},
        {"minecraft:netherite_block", SOLAR_TEXT("Netherite Block"), "textures/blocks/netherite_block", C::Other},
        {"minecraft:gold_block", SOLAR_TEXT("Gold Block"), "textures/blocks/gold_block", C::Other},
        {"minecraft:iron_block", SOLAR_TEXT("Iron Block"), "textures/blocks/iron_block", C::Other},
        {"minecraft:raw_gold_block", SOLAR_TEXT("Raw Gold Block"), "textures/blocks/raw_gold_block", C::Other},
        {"minecraft:raw_iron_block", SOLAR_TEXT("Raw Iron Block"), "textures/blocks/raw_iron_block", C::Other},
        {"minecraft:glowstone", SOLAR_TEXT("Glowstone"), "textures/blocks/glowstone", C::Other},
        {"minecraft:slime", SOLAR_TEXT("Slime Block"), "textures/blocks/slime", C::Other},
        {"minecraft:honey_block", SOLAR_TEXT("Honey Block"), "textures/blocks/honey_side", C::Other},
        {"minecraft:web", SOLAR_TEXT("Cobweb"), "textures/blocks/web", C::Other},
        {"minecraft:monster_egg", SOLAR_TEXT("Infested Block"), "textures/blocks/cobblestone", C::Other},
    };
    return kBlocks;
}

std::string normaliseBlock(std::string name) {
    const auto first = name.find_first_not_of(' ');
    const auto last = name.find_last_not_of(' ');
    name = lower(first == std::string::npos ? std::string() : name.substr(first, last - first + 1));
    if (!name.empty() && name.find(':') == std::string::npos) {
        name = "minecraft:" + name;
    }
    return name;
}

std::vector<std::string> splitBlocks(const std::string &text) {
    std::vector<std::string> names;
    size_t start = 0;
    while (start <= text.size()) {
        const auto end = text.find(',', start);
        const auto name = normaliseBlock(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (!name.empty()) {
            names.push_back(name);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return names;
}

std::string joinBlocks(const std::vector<std::string> &names) {
    std::string joined;
    for (const auto &name : names) {
        joined += (joined.empty() ? "" : ",") + name;
    }
    return joined;
}

bool isOre(const std::string &name) {
    const auto value = trimmed(name);
    return contains(value, "_ore") || value == "ancient_debris";
}

bool isBase(const std::string &name) {
    static const std::set<std::string> kBases = {
        "chest",  "trapped_chest", "ender_chest", "barrel",         "shulker_box",      "furnace",
        "blast_furnace", "smoker", "brewing_stand", "hopper",       "dispenser",        "dropper",
        "crafting_table", "enchanting_table", "anvil", "beacon",   "spawner"};
    return kBases.count(trimmed(name)) != 0;
}

uint32_t defaultColor(const std::string &name) {
    const auto value = trimmed(name);
    if (contains(value, "water")) {
        return 0x1972FF;
    }
    if (contains(value, "lava")) {
        return 0xFF4C0C;
    }
    if (isBase(name)) {
        return 0xFFA519;
    }
    if (contains(value, "diamond")) {
        return 0x5BD6ED;
    }
    if (contains(value, "emerald")) {
        return 0x4FC677;
    }
    if (contains(value, "gold")) {
        return 0xF9CC3D;
    }
    if (contains(value, "redstone")) {
        return 0xCC3333;
    }
    if (contains(value, "lapis")) {
        return 0x284CCC;
    }
    if (contains(value, "iron")) {
        return 0xD8C4AD;
    }
    if (contains(value, "copper")) {
        return 0xDD8C5B;
    }
    if (contains(value, "coal")) {
        return 0x262626;
    }
    if (value == "ancient_debris") {
        return 0x99594C;
    }
    return 0xFFFFFF;
}

std::optional<uint32_t> parseHex(const std::string &text) {
    std::string value;
    for (const char character : text) {
        if (character != '#' && character != ' ') {
            value += character;
        }
    }
    if (value.size() != 6 || !std::all_of(value.begin(), value.end(), [](unsigned char character) {
            return std::isxdigit(character) != 0;
        })) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(std::stoul(value, nullptr, 16));
}

std::string hex(uint32_t color) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "%06x", color & 0xFFFFFFu);
    return buffer;
}

std::map<std::string, uint32_t> parseColors(const std::string &text) {
    std::map<std::string, uint32_t> colors;
    for (const auto &entry : splitBlocks(text)) {
        const auto separator = entry.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        if (const auto color = parseHex(entry.substr(separator + 1))) {
            colors[normaliseBlock(entry.substr(0, separator))] = *color;
        }
    }
    return colors;
}

std::string formatColors(const std::map<std::string, uint32_t> &colors) {
    std::string text;
    for (const auto &[name, color] : colors) {
        text += (text.empty() ? "" : ",") + name + "=" + hex(color);
    }
    return text;
}

std::optional<size_t> paletteIndex(uint32_t color) {
    for (size_t index = 0; index < kPalette.size(); ++index) {
        if (kPalette[index] == (color & 0xFFFFFFu)) {
            return index;
        }
    }
    return std::nullopt;
}

bool Selection::coveredByCategory(const std::string &name) const {
    if (isWater(name)) {
        return water;
    }
    if (isLava(name)) {
        return lava;
    }
    if (isOre(name)) {
        return ores;
    }
    return isBase(name) && bases;
}

bool Selection::configured(const std::string &name) const {
    if (name.empty() || name == "minecraft:air") {
        return false;
    }
    const auto normalised = normaliseBlock(name);
    if (excluded.count(normalised) != 0) {
        return false;
    }
    return custom.count(normalised) != 0 || coveredByCategory(name);
}

uint32_t Selection::color(const std::string &name) const {
    const auto found = colors.find(normaliseBlock(name));
    return found != colors.end() ? found->second : defaultColor(name);
}

Selection selectionOf(const Module &xray) {
    const auto setting = [&xray](const char *key) {
        const auto *found = xray.findSetting(key);
        return found == nullptr ? std::string() : found->valueText();
    };
    Selection selection;
    selection.ores = setting("ores") == "on";
    selection.bases = setting("bases") == "on";
    selection.water = setting("water") == "on";
    selection.lava = setting("lava") == "on";
    const auto custom = splitBlocks(setting("custom_blocks"));
    const auto excluded = splitBlocks(setting("excluded_blocks"));
    selection.custom = {custom.begin(), custom.end()};
    selection.excluded = {excluded.begin(), excluded.end()};
    selection.colors = parseColors(setting("esp_colors"));
    return selection;
}

}
