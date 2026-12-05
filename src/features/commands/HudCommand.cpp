#include "solar/interface/command/Command.h"
#include "solar/interface/form/MenuForm.h"
#include "solar/interface/module/HudChannel.h"
#include "solar/interface/module/Translate.h"

#include <array>
#include <memory>
#include <optional>
#include <string>

namespace solar {
namespace {

struct HudElement {
    const char *id;
    const char *name;
};

constexpr std::array<HudElement, 11> kElements = {{
    {"array_list", "ArrayList"},
    {"target_hud", "TargetHUD"},
    {"keystrokes", "Keystrokes"},
    {"coordinates_hud", "Coordinates"},
    {"armor_hud", "ArmorHUD"},
    {"effects_hud", "EffectHUD"},
    {"counters_hud", "Counters"},
    {"paper_doll", "PaperDoll"},
    {"minimap", "Minimap"},
    {"inventory_hud", "Inventory"},
    {"notifications", "Notifications"},
}};

const std::string kEditorTitle = "solar_hud_editor|";
const std::string kPlacingTitle = kEditorTitle + "placing|";
constexpr size_t kCells = static_cast<size_t>(HudChannel::kGridColumns * HudChannel::kGridRows);
constexpr size_t kResetButton = kCells + kElements.size();
constexpr size_t kDoneButton = kResetButton + 1;

int position(Module &module, const char *key) {
    const auto *setting = module.findSetting(key);
    return setting == nullptr ? 0 : std::stoi(setting->valueText());
}

class HudEditor : public std::enable_shared_from_this<HudEditor> {
public:
    HudEditor(ModuleContext &session, ModuleHost &host) : session_(session), host_(host) {
    }

    void show() {
        const bool placing = selected_.has_value();
        MenuForm form(placing ? kPlacingTitle + trf(session_, "Place {0}", {kElements[*selected_].name})
                              : kEditorTitle + tr(session_, "Edit HUD"));
        form.body(placing ? tr(session_, "Click the cell to move it to.")
                          : tr(session_, "Pick an element below, or click one on the grid."));
        for (size_t cell = 0; cell < kCells; ++cell) {
            form.button(occupants(cell));
        }
        for (const auto &element : kElements) {
            form.button(element.name);
        }
        form.button("Reset");
        form.button("Done");
        session_.showMenu(form, [self = shared_from_this()](size_t button) { self->choose(button); });
    }

private:
    void choose(size_t button) {
        if (button < kCells) {
            if (selected_) {
                move(*selected_, button);
                selected_.reset();
            } else if (const auto element = elementAt(button)) {
                selected_ = element;
            }
        } else if (button < kResetButton) {
            selected_ = button - kCells;
        } else if (button == kResetButton) {
            reset();
        } else {
            return;
        }
        show();
    }

    std::string occupants(size_t cell) {
        std::string names;
        for (const auto &element : kElements) {
            auto *module = host_.find(element.id);
            if (module != nullptr && host_.isEnabled(*module) && cellOf(*module) == cell) {
                names += (names.empty() ? "" : ", ") + std::string(element.name);
            }
        }
        return names;
    }

    std::optional<size_t> elementAt(size_t cell) {
        for (size_t index = 0; index < kElements.size(); ++index) {
            auto *module = host_.find(kElements[index].id);
            if (module != nullptr && host_.isEnabled(*module) && cellOf(*module) == cell) {
                return index;
            }
        }
        return std::nullopt;
    }

    static size_t cellOf(Module &module) {
        return static_cast<size_t>(position(module, "pos_y") * HudChannel::kGridColumns + position(module, "pos_x"));
    }

    void move(size_t element, size_t cell) {
        auto *module = host_.find(kElements[element].id);
        auto *x = module == nullptr ? nullptr : module->findSetting("pos_x");
        auto *y = module == nullptr ? nullptr : module->findSetting("pos_y");
        if (x == nullptr || y == nullptr) {
            return;
        }
        host_.setSetting(*module, *x, std::to_string(cell % HudChannel::kGridColumns));
        host_.setSetting(*module, *y, std::to_string(cell / HudChannel::kGridColumns));
        host_.setEnabled(*module, true);
    }

    void reset() {
        for (const auto &element : kElements) {
            auto *module = host_.find(element.id);
            if (module == nullptr) {
                continue;
            }
            for (const char *key : {"pos_x", "pos_y"}) {
                if (auto *setting = module->findSetting(key)) {
                    setting->reset();
                    host_.setSetting(*module, *setting, setting->valueText());
                }
            }
        }
    }

    ModuleContext &session_;
    ModuleHost &host_;
    std::optional<size_t> selected_;
};

class HudCommand final : public Command {
public:
    HudCommand() : Command({"hud", {"hudeditor"}, "Moves the HUD elements on the screen", ""}) {
    }

    void execute(CommandContext &context) override {
        std::make_shared<HudEditor>(context.session(), context.modules())->show();
    }
};

SOLAR_COMMAND(HudCommand);

}
}
