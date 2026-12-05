#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace solar {
class Module;
}

namespace solar::xray {


enum class BlockCategory {
    Ores,
    Storage,
    Other
};

struct PickerBlock {
    const char *id;
    const char *name;
    const char *texture;
    BlockCategory category;
};

const std::vector<PickerBlock> &pickerBlocks();

inline constexpr std::array<uint32_t, 24> kPalette = {
    0x5BD6ED, 0x4FC677, 0xF9CC3D, 0xCC3333, 0x284CCC, 0xD8C4AD, 0xDD8C5B, 0x262626,
    0x99594C, 0xFFA519, 0x1972FF, 0xFF4C0C, 0xFFFFFF, 0xAAAAAA, 0xFF77C8, 0xD63CE0,
    0x8A3CFF, 0x9BFF3A, 0x1FC9A9, 0x7FD4FF, 0xFFF23A, 0xFFB300, 0xFF3D6E, 0x7A4A22};

std::string normaliseBlock(std::string name);
std::vector<std::string> splitBlocks(const std::string &text);
std::string joinBlocks(const std::vector<std::string> &names);

bool isOre(const std::string &name);
bool isBase(const std::string &name);

uint32_t defaultColor(const std::string &name);
std::map<std::string, uint32_t> parseColors(const std::string &text);
std::string formatColors(const std::map<std::string, uint32_t> &colors);
std::optional<uint32_t> parseHex(const std::string &text);
std::string hex(uint32_t color);
std::optional<size_t> paletteIndex(uint32_t color);

struct Selection {
    bool ores = true;
    bool bases = false;
    bool water = false;
    bool lava = false;
    std::set<std::string> custom;
    std::set<std::string> excluded;
    std::map<std::string, uint32_t> colors;

    bool configured(const std::string &name) const;
    bool coveredByCategory(const std::string &name) const;
    uint32_t color(const std::string &name) const;
};

Selection selectionOf(const Module &xray);

}
