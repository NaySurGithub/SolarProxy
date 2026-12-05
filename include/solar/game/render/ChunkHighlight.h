#pragma once

#include "solar/game/render/ShapeCanvas.h"

#include <cstdint>
#include <string>
#include <vector>

namespace solar {

inline constexpr int kChunkHighlightAlphaMaximum = 10;

const std::vector<std::string> &chunkHighlightColorNames();
uint32_t chunkHighlightColor(const std::string &name, int alpha);
void drawChunkHighlight(ShapeCanvas &canvas, const std::string &key, int chunkX, int chunkZ, uint32_t color);

}
