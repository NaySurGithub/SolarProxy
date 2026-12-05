#include "solar/game/render/ChunkHighlight.h"

#include "solar/game/render/Shape.h"

#include <algorithm>

namespace solar {
namespace {

constexpr float kHighlightY = 62.0f;
constexpr float kHighlightScale = 80.0f;
const std::string kHighlightText = "\xE2\x96\x88";

}

const std::vector<std::string> &chunkHighlightColorNames() {
    static const std::vector<std::string> names = {"Green", "Blue", "Red", "Purple", "Orange"};
    return names;
}

uint32_t chunkHighlightColor(const std::string &name, int alpha) {
    const auto value = static_cast<uint8_t>(std::clamp(alpha, 1, kChunkHighlightAlphaMaximum) * 255 /
                                            kChunkHighlightAlphaMaximum);
    if (name == "Blue") {
        return argb(95, 210, 255, value);
    }
    if (name == "Red") {
        return argb(255, 40, 40, value);
    }
    if (name == "Purple") {
        return argb(186, 85, 255, value);
    }
    if (name == "Orange") {
        return argb(255, 132, 32, value);
    }
    return argb(0, 255, 90, value);
}

void drawChunkHighlight(ShapeCanvas &canvas, const std::string &key, int chunkX, int chunkZ, uint32_t color) {
    auto &highlight =
        canvas.text(key, {chunkX * 16 + 8.0f, kHighlightY, chunkZ * 16 + 8.0f}, kHighlightText, color);
    highlight.rotation = Vector3f{90.0f, 0.0f, 0.0f};
    highlight.scale = kHighlightScale;
    highlight.useRotation = true;
    highlight.background = 0;
    highlight.showBackface = true;
    highlight.showTextBackface = true;
}

}
