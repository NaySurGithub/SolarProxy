#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace solar {

class ModuleContext;

using ColorPicked = std::function<void(std::optional<uint32_t> color)>;

void openColorPicker(ModuleContext &context, const std::string &name, uint32_t initial, ColorPicked picked);

uint32_t colorPickerColor(int hue, int column, int row);

}
