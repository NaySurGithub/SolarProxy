#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <optional>
#include <string>

namespace solar {

constexpr uint32_t argb(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255) {
    return uint32_t{alpha} << 24 | uint32_t{red} << 16 | uint32_t{green} << 8 | uint32_t{blue};
}

uint32_t parseColor(const std::string &text, uint32_t fallback);
uint32_t withAlpha(uint32_t color, uint8_t alpha);

enum class ShapeKind {
    Line,
    Box,
    Text,
    Sphere,
    Circle,
    Arrow
};

struct Shape {
    ShapeKind kind = ShapeKind::Line;
    Vector3f position;
    Vector3f end;
    Vector3f bounds;
    float scale = 1.0f;
    std::optional<Vector3f> rotation;
    uint32_t color = argb(255, 255, 255);
    std::optional<float> maxRenderDistance;
    int32_t dimension = 0;
    std::optional<int64_t> attachedTo;
    int32_t segments = 0;
    std::string text;
    std::optional<uint32_t> background;
    bool useRotation = false;
    bool depthTest = false;
    bool showBackface = true;
    bool showTextBackface = true;

    bool operator==(const Shape &other) const;
    bool operator!=(const Shape &other) const;
};

}
