#include "solar/interface/module/BlockPicker.h"

#include "solar/core/ChatStyle.h"
#include "solar/interface/form/ColorPicker.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/form/MenuForm.h"
#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"
#include "solar/interface/module/XraySelection.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

const std::string kTitle = "solar_block_picker|";
const std::string kFormTitle = "solar_settings|";
constexpr std::array<const char *, 4> kFilters = {SOLAR_TEXT("Ores"), SOLAR_TEXT("Storage"), SOLAR_TEXT("Other"),
                                                   SOLAR_TEXT("Enabled")};
constexpr size_t kEnabledFilter = 3;
constexpr size_t kPrevious = kFilters.size();
constexpr size_t kNext = kPrevious + 1;
constexpr size_t kSearch = kNext + 1;
constexpr size_t kDone = kSearch + 1;
constexpr size_t kFirstTile = kDone + 1;
constexpr size_t kTiles = 24;
constexpr size_t kDetail = kFirstTile + kTiles;
constexpr size_t kFirstSwatch = kDetail + 1;
constexpr size_t kCustom = kFirstSwatch + xray::kPalette.size();
constexpr size_t kReset = kCustom + 1;
constexpr size_t kTextureWidth = 48;
constexpr size_t kQueryLength = 32;
const std::string kOn = "@1";
const std::string kOff = "@0";

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

class BlockPicker : public std::enable_shared_from_this<BlockPicker> {
public:
    BlockPicker(ModuleContext &session, ModuleHost &host) : session_(session), host_(host) {
    }

    void show() {
        auto *module = xray();
        if (module == nullptr) {
            return;
        }
        const auto selection = currentSelection(*module);
        const auto blocks = filtered(selection);
        const size_t pages = std::max<size_t>(1, (blocks.size() + kTiles - 1) / kTiles);
        page_ = std::min(page_, pages - 1);
        size_t enabled = 0;
        for (const auto &block : xray::pickerBlocks()) {
            enabled += selection.configured(block.id) ? 1 : 0;
        }

        MenuForm form(kTitle + (query_ ? trf(session_, "Search: {0}", {*query_}) : tr(session_, kFilters[filter_])));
        std::string body = trf(session_, "Page {0}/{1}", {std::to_string(page_ + 1), std::to_string(pages)}) +
                           "  -  " + trf(session_, "{0} blocks enabled", {std::to_string(enabled)});
        if (!host_.isEnabled(*module)) {
            body += "  -  " + tr(session_, "Xray is off");
        }
        form.body(body);
        for (size_t index = 0; index < kFilters.size(); ++index) {
            form.button((!query_ && index == filter_ ? kOn : kOff) + tr(session_, kFilters[index]));
        }
        form.button(page_ > 0 ? kOn + "<" : kOff + "<");
        form.button(page_ + 1 < pages ? kOn + ">" : kOff + ">");
        form.button(query_ ? kOn + chat::code('f') + *query_ : kOff);
        form.button(kOn);
        shown_.clear();
        for (size_t tile = 0; tile < kTiles; ++tile) {
            const size_t index = page_ * kTiles + tile;
            if (index >= blocks.size()) {
                form.button("");
                continue;
            }
            form.button(blockText(*blocks[index], selection));
            shown_.push_back(blocks[index]->id);
        }
        const auto *selected = selectedBlock();
        form.button(selected != nullptr ? blockText(*selected, selection) : std::string());
        const uint32_t color = selected != nullptr ? selection.color(selected->id) : 0;
        const auto swatch = xray::paletteIndex(color);
        for (size_t index = 0; index < xray::kPalette.size(); ++index) {
            form.button(selected == nullptr ? std::string() : swatch && *swatch == index ? kOn : kOff);
        }
        if (selected == nullptr) {
            form.button("");
            form.button("");
        } else {
            form.button(swatch ? kOff : kOn + chat::code('f') + "#" + xray::hex(color));
            form.button(kOn);
        }
        session_.showMenu(form, [self = shared_from_this()](size_t button) { self->choose(button); });
    }

private:
    Module *xray() const {
        return host_.find("xray");
    }

    static std::string setting(Module &module, const char *key) {
        const auto *found = module.findSetting(key);
        return found == nullptr ? std::string() : found->valueText();
    }

    static xray::Selection currentSelection(Module &module) {
        return xray::selectionOf(module);
    }

    std::vector<const xray::PickerBlock *> filtered(const xray::Selection &selection) const {
        std::vector<const xray::PickerBlock *> result;
        const auto query = query_ ? lowered(*query_) : std::string();
        for (const auto &block : xray::pickerBlocks()) {
            bool keep;
            if (query_) {
                keep = lowered(block.name).find(query) != std::string::npos ||
                       lowered(block.id).find(query) != std::string::npos;
            } else if (filter_ == kEnabledFilter) {
                keep = selection.configured(block.id);
            } else {
                keep = static_cast<size_t>(block.category) == filter_;
            }
            if (keep) {
                result.push_back(&block);
            }
        }
        return result;
    }

    std::string blockText(const xray::PickerBlock &block, const xray::Selection &selection) const {
        const uint32_t color = selection.color(block.id);
        const auto swatch = xray::paletteIndex(color);
        std::string text = selection.configured(block.id) ? kOn : kOff;
        text += selected_ == block.id ? 'S' : 'x';
        text += swatch ? static_cast<char>('a' + *swatch) : 'z';
        text += xray::hex(color);
        std::string texture = block.texture;
        texture.resize(kTextureWidth, '~');
        return text + texture + chat::code('r') + tr(session_, block.name);
    }

    const xray::PickerBlock *selectedBlock() const {
        for (const auto &block : xray::pickerBlocks()) {
            if (selected_ == block.id) {
                return &block;
            }
        }
        return nullptr;
    }

    void choose(size_t button) {
        auto *module = xray();
        if (module == nullptr || button == kDone) {
            return;
        }
        if (button < kFilters.size()) {
            filter_ = button;
            query_.reset();
            page_ = 0;
        } else if (button == kPrevious) {
            page_ = page_ > 0 ? page_ - 1 : 0;
        } else if (button == kNext) {
            ++page_;
        } else if (button == kSearch) {
            search();
            return;
        } else if (button < kDetail) {
            const size_t tile = button - kFirstTile;
            if (tile < shown_.size()) {
                if (selected_ == shown_[tile]) {
                    toggle(*module, shown_[tile]);
                } else {
                    selected_ = shown_[tile];
                }
            }
        } else if (button == kDetail) {
            if (!selected_.empty()) {
                toggle(*module, selected_);
            }
        } else if (button < kCustom) {
            setColor(*module, xray::kPalette[button - kFirstSwatch]);
        } else if (button == kCustom) {
            customColor();
            return;
        } else if (button == kReset) {
            auto colors = xray::parseColors(setting(*module, "esp_colors"));
            colors.erase(selected_);
            write(*module, "esp_colors", xray::formatColors(colors));
        }
        show();
    }

    void write(Module &module, const char *key, const std::string &value) {
        if (auto *found = module.findSetting(key)) {
            host_.setSetting(module, *found, value);
        }
    }

    void toggle(Module &module, const std::string &id) {
        const auto selection = currentSelection(module);
        auto custom = xray::splitBlocks(setting(module, "custom_blocks"));
        auto excluded = xray::splitBlocks(setting(module, "excluded_blocks"));
        const auto drop = [&id](std::vector<std::string> &names) {
            names.erase(std::remove(names.begin(), names.end(), id), names.end());
        };
        drop(custom);
        drop(excluded);
        if (selection.configured(id)) {
            if (selection.coveredByCategory(id)) {
                excluded.push_back(id);
            }
        } else if (!selection.coveredByCategory(id)) {
            custom.push_back(id);
        }
        write(module, "custom_blocks", xray::joinBlocks(custom));
        write(module, "excluded_blocks", xray::joinBlocks(excluded));
    }

    void setColor(Module &module, uint32_t color) {
        if (selected_.empty()) {
            return;
        }
        auto colors = xray::parseColors(setting(module, "esp_colors"));
        if (color == xray::defaultColor(selected_)) {
            colors.erase(selected_);
        } else {
            colors[selected_] = color;
        }
        write(module, "esp_colors", xray::formatColors(colors));
    }

    void search() {
        CustomForm form(kFormTitle + tr(session_, "Search blocks"));
        form.input(tr(session_, "Block name"), tr(session_, "e.g. diamond"), query_.value_or(""));
        session_.showForm(form, [self = shared_from_this()](const json::Value *values) {
            if (values != nullptr && values->mType == json::Value::Type::Array && !values->mArray.empty() &&
                values->mArray.front()->isString()) {
                const auto query = trimmed(values->mArray.front()->mString).substr(0, kQueryLength);
                self->query_ = query.empty() ? std::nullopt : std::optional<std::string>(query);
                self->page_ = 0;
            }
            self->show();
        });
    }

    void customColor() {
        auto *module = xray();
        const auto *block = selectedBlock();
        if (module == nullptr || block == nullptr) {
            return;
        }
        const uint32_t color = currentSelection(*module).color(block->id);
        openColorPicker(session_, trf(session_, "{0} color", {tr(session_, block->name)}), color,
                        [self = shared_from_this()](std::optional<uint32_t> picked) {
                            auto *module = self->xray();
                            if (module != nullptr && picked) {
                                self->setColor(*module, *picked);
                            }
                            self->show();
                        });
    }

    ModuleContext &session_;
    ModuleHost &host_;
    size_t filter_ = 0;
    size_t page_ = 0;
    std::optional<std::string> query_;
    std::string selected_;
    std::vector<std::string> shown_;
};

}

void openBlockPicker(ModuleContext &context, ModuleHost &host) {
    std::make_shared<BlockPicker>(context, host)->show();
}

}
