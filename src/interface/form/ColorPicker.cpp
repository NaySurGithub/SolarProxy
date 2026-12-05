#include "solar/interface/form/ColorPicker.h"

#include "solar/core/ChatStyle.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/form/MenuForm.h"
#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <limits>
#include <memory>

namespace solar {
namespace {

const std::string kTitle = "solar_color_picker|";
const std::string kFormTitle = "solar_settings|";
const std::string kPlane = "textures/solar_ui/picker/hue_";
constexpr int kCells = 12;
constexpr int kHues = 36;
constexpr size_t kFirstCell = 1;
constexpr size_t kFirstHue = kFirstCell + kCells * kCells;
constexpr size_t kHex = kFirstHue + kHues;
constexpr size_t kCancel = kHex + 1;
constexpr size_t kDone = kCancel + 1;
const std::string kOn = "@1";
const std::string kOff = "@0";

std::string hex(uint32_t color) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "%06x", color & 0xFFFFFFu);
    return buffer;
}

std::optional<uint32_t> parseHex(const std::string &text) {
    std::string digits;
    for (const char character : text) {
        if (character != '#' && !std::isspace(static_cast<unsigned char>(character))) {
            digits += character;
        }
    }
    if (digits.size() != 6 || !std::all_of(digits.begin(), digits.end(), [](unsigned char character) {
            return std::isxdigit(character) != 0;
        })) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(std::stoul(digits, nullptr, 16));
}

double channelDistance(uint32_t left, uint32_t right) {
    double total = 0.0;
    for (const int shift : {16, 8, 0}) {
        const double difference = static_cast<double>((left >> shift) & 0xFF) - ((right >> shift) & 0xFF);
        total += difference * difference;
    }
    return total;
}

class ColorPicker : public std::enable_shared_from_this<ColorPicker> {
public:
    ColorPicker(ModuleContext &context, std::string name, uint32_t initial, ColorPicked picked)
        : context_(context), name_(std::move(name)), picked_(std::move(picked)) {
        select(initial);
    }

    void show() {
        MenuForm form(kTitle + tr(context_, name_));
        form.body("#" + hex(color()));
        const std::string plane = kPlane + (hue_ < 10 ? "0" : "") + std::to_string(hue_);
        form.button(std::string("@p") + static_cast<char>('a' + column_) + static_cast<char>('A' + row_), plane);
        for (int row = 0; row < kCells; ++row) {
            for (int column = 0; column < kCells; ++column) {
                form.button(row == row_ && column == column_ ? kOn : kOff);
            }
        }
        for (int hue = 0; hue < kHues; ++hue) {
            form.button(hue == hue_ ? kOn : kOff);
        }
        form.button(kOff);
        form.button(kOff);
        form.button(kOn + chat::code('f') + "#" + hex(color()));
        context_.showMenu(form, [self = shared_from_this()](size_t button) { self->choose(button); });
    }

private:
    uint32_t color() const {
        return exact_ ? *exact_ : colorPickerColor(hue_, column_, row_);
    }

    void select(uint32_t color) {
        double best = std::numeric_limits<double>::max();
        for (int hue = 0; hue < kHues; ++hue) {
            for (int row = 0; row < kCells; ++row) {
                for (int column = 0; column < kCells; ++column) {
                    const double distance = channelDistance(color, colorPickerColor(hue, column, row));
                    if (distance < best) {
                        best = distance;
                        hue_ = hue;
                        row_ = row;
                        column_ = column;
                    }
                }
            }
        }
        exact_ = best == 0.0 ? std::nullopt : std::optional<uint32_t>(color & 0xFFFFFFu);
    }

    void choose(size_t button) {
        if (button < kFirstCell) {
            return show();
        }
        if (button < kFirstHue) {
            row_ = static_cast<int>(button - kFirstCell) / kCells;
            column_ = static_cast<int>(button - kFirstCell) % kCells;
            exact_.reset();
        } else if (button < kHex) {
            hue_ = static_cast<int>(button - kFirstHue);
            exact_.reset();
        } else if (button == kHex) {
            askHex();
            return;
        } else if (button == kCancel) {
            picked_(std::nullopt);
            return;
        } else if (button == kDone) {
            picked_(color());
            return;
        }
        show();
    }

    void askHex() {
        CustomForm form(kFormTitle + tr(context_, name_));
        form.input(tr(context_, "Hex color"), tr(context_, "e.g. ff8800"), hex(color()));
        context_.showForm(form, [self = shared_from_this()](const json::Value *values) {
            if (values != nullptr && values->mType == json::Value::Type::Array && !values->mArray.empty() &&
                values->mArray.front()->isString()) {
                if (const auto typed = parseHex(values->mArray.front()->mString)) {
                    self->select(*typed);
                }
            }
            self->show();
        });
    }

    ModuleContext &context_;
    std::string name_;
    ColorPicked picked_;
    int hue_ = 0;
    int row_ = 0;
    int column_ = 0;
    std::optional<uint32_t> exact_;
};

}

uint32_t colorPickerColor(int hue, int column, int row) {
    constexpr int span = kCells - 1;
    const int sector = hue * 6 / kHues;
    const int k = hue * 6 % kHues;
    const long long denominator = static_cast<long long>(span) * span * kHues;
    const long long value = static_cast<long long>(span - row) * span * kHues;
    const long long p = static_cast<long long>(span - row) * (span - column) * kHues;
    const long long q = static_cast<long long>(span - row) * (span * kHues - column * k);
    const long long t = static_cast<long long>(span - row) * (span * kHues - column * (kHues - k));
    long long r = value, g = value, b = value;
    switch (sector % 6) {
    case 0: r = value; g = t; b = p; break;
    case 1: r = q; g = value; b = p; break;
    case 2: r = p; g = value; b = t; break;
    case 3: r = p; g = q; b = value; break;
    case 4: r = t; g = p; b = value; break;
    default: r = value; g = p; b = q; break;
    }
    const auto channel = [denominator](long long numerator) {
        return static_cast<uint32_t>((255 * numerator * 2 + denominator) / (2 * denominator));
    };
    return channel(r) << 16 | channel(g) << 8 | channel(b);
}

void openColorPicker(ModuleContext &context, const std::string &name, uint32_t initial, ColorPicked picked) {
    std::make_shared<ColorPicker>(context, name, initial, std::move(picked))->show();
}

}
