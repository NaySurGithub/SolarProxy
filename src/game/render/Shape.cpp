#include "solar/game/render/Shape.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace solar {
namespace {

bool same(const Vector3f &left, const Vector3f &right) {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

bool sameRotation(const std::optional<Vector3f> &left, const std::optional<Vector3f> &right) {
    if (left.has_value() != right.has_value()) {
        return false;
    }
    return !left || same(*left, *right);
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

}

uint32_t parseColor(const std::string &text, uint32_t fallback) {
    static const std::map<std::string, uint32_t> kNamed = {
        {"white", argb(255, 255, 255)}, {"red", argb(255, 38, 38)},    {"orange", argb(255, 149, 38)},
        {"yellow", argb(255, 233, 38)}, {"green", argb(56, 224, 56)},  {"aqua", argb(56, 224, 224)},
        {"blue", argb(56, 122, 255)},   {"purple", argb(178, 82, 255)}, {"pink", argb(255, 105, 205)},
        {"black", argb(0, 0, 0)}};
    std::string value = trimmed(text);
    if (value.size() == 7 && value.front() == '#' &&
        std::all_of(value.begin() + 1, value.end(), [](unsigned char character) {
            return std::isxdigit(character) != 0;
        })) {
        return 0xFF000000u | static_cast<uint32_t>(std::stoul(value.substr(1), nullptr, 16));
    }
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    const auto named = kNamed.find(value);
    return named == kNamed.end() ? fallback : named->second;
}

uint32_t withAlpha(uint32_t color, uint8_t alpha) {
    return (color & 0x00FFFFFFu) | uint32_t{alpha} << 24;
}

bool Shape::operator==(const Shape &other) const {
    return kind == other.kind && same(position, other.position) && same(end, other.end) &&
           sameRotation(rotation, other.rotation) && useRotation == other.useRotation &&
           same(bounds, other.bounds) && scale == other.scale && color == other.color &&
           maxRenderDistance == other.maxRenderDistance && dimension == other.dimension && attachedTo == other.attachedTo &&
           segments == other.segments && text == other.text && background == other.background &&
           depthTest == other.depthTest && showBackface == other.showBackface &&
           showTextBackface == other.showTextBackface;
}

bool Shape::operator!=(const Shape &other) const {
    return !(*this == other);
}

}
