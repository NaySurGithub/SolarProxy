#include "solar/game/render/ItemGlyphs.h"

#include <algorithm>
#include <cstdint>

namespace solar {
namespace {

constexpr uint32_t kGlyphBase = 0xE600;
constexpr uint32_t kFallbackGlyph = 9671;

std::string encode(uint32_t codepoint) {
    std::string text;
    if (codepoint < 0x80) {
        text.push_back(static_cast<char>(codepoint));
    } else if (codepoint < 0x800) {
        text.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else {
        text.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
    return text;
}

}

const std::vector<std::string> &vanillaItemNames() {
    static const std::vector<std::string> kNames = {
#include "ItemGlyphNames.inc"
    };
    return kNames;
}

std::string itemGlyph(std::string name) {
    if (name.find(':') == std::string::npos) {
        name = "minecraft:" + name;
    }
    const auto &names = vanillaItemNames();
    const auto found = std::lower_bound(names.begin(), names.end(), name);
    if (found == names.end() || *found != name) {
        return encode(kFallbackGlyph);
    }
    return encode(kGlyphBase + static_cast<uint32_t>(found - names.begin()));
}

}
