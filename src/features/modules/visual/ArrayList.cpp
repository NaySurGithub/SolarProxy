#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <cctype>
#include <array>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int kRefreshTicks = 5;
constexpr int kDefaultGlyphWidth = 6;
constexpr char kFirstGlyph = 0x20;

constexpr size_t kRows = 24;
constexpr size_t kRowWidth = 24;
const std::string kHeaderTag = "=s";

constexpr std::array<int, 95> kGlyphWidths = {
    4, 2, 5, 6, 6, 6, 6, 3, 5, 5, 5, 6, 2, 6, 2, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 2, 2, 5, 6, 5, 6,
    7, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 4, 6, 6,
    3, 6, 6, 6, 6, 6, 5, 6, 6, 2, 6, 5, 3, 6, 6, 6, 6, 6, 6, 6, 4, 6, 6, 6, 6, 6, 6, 5, 2, 5, 7,
};

int textWidth(const std::string &text) {
    int width = 0;
    for (const char character : text) {
        const int index = character - kFirstGlyph;
        width += index >= 0 && index < static_cast<int>(kGlyphWidths.size()) ? kGlyphWidths[static_cast<size_t>(index)]
                                                                                : kDefaultGlyphWidth;
    }
    return width;
}

class ArrayList final : public Module {
public:
    ArrayList()
        : Module({"array_list", "ArrayList", ModuleCategory::Visual,
                  "Shows the list of enabled modules on the side of the screen"}),
          positionX_(integer("pos_x", "Position X", HudChannel::kGridColumns - 1, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", 0, 0, HudChannel::kGridRows - 1)),
          rgb_(toggle("rgb", "RGB", false)),
          color_(choice("color", "Color",
                        {"Orange", "Red", "Yellow", "Green", "Aqua", "Blue", "Purple", "White"}, "Orange")),
          moduleInfo_(toggle("module_info", "Module Info", true)) {
        moduleInfo_.setHint("Shows each module's main setting in grey after its name");
    }

    void onEnable(ModuleContext &context) override {
        ticks_ = 0;
        refresh(context);
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::ArrayList);
    }

    void onSettingsChanged(ModuleContext &context) override {
        refresh(context);
    }

    void onTick(ModuleContext &context) override {
        if (++ticks_ < kRefreshTicks) {
            return;
        }
        ticks_ = 0;
        refresh(context);
    }

private:
    void refresh(ModuleContext &context) {
        auto &hud = context.automation().hud;
        if (moduleEnabled(context, "ghost")) {
            hud.hide(HudSection::ArrayList);
            return;
        }
        std::string section = "@a" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += rgb_.value() ? 'W' : 'S';
        section += static_cast<char>(std::tolower(static_cast<unsigned char>(color_.value().front())));
        section += kHeaderTag;
        const auto names = activeModules(context);
        for (size_t row = 0; row < kRows; ++row) {
            if (row >= names.size()) {
                section += HudChannel::text({}, kRowWidth);
                continue;
            }
            const auto reset = chat::code('r');
            section += reset + HudChannel::text(names[row], kRowWidth - reset.size());
        }
        hud.set(HudSection::ArrayList, section);
    }

    std::vector<std::string> activeModules(ModuleContext &context) const {
        std::vector<std::pair<std::string, int>> active;
        const size_t room = kRowWidth - chat::code('r').size();
        if (auto *host = context.moduleHost()) {
            for (auto *module : host->modules()) {
                if (!host->isEnabled(*module)) continue;
                const auto &name = module->info().name;
                std::string line = name;
                int width = textWidth(name);
                if (moduleInfo_.value()) {
                    const auto info = module->arrayInfo();
                    const auto grey = " " + chat::code('7') + info;
                    if (!info.empty() && line.size() + grey.size() <= room) {
                        line += grey;
                        width += textWidth(" " + info);
                    }
                }
                active.emplace_back(line, width);
            }
        }
        std::sort(active.begin(), active.end(), [](const auto &left, const auto &right) {
            return left.second == right.second ? left.first < right.first : left.second > right.second;
        });
        std::vector<std::string> lines;
        for (auto &entry : active) lines.push_back(std::move(entry.first));
        return lines;
    }

    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    ToggleSetting &rgb_;
    ChoiceSetting &color_;
    ToggleSetting &moduleInfo_;
    int ticks_ = 0;
};

SOLAR_MODULE(ArrayList);

}
}
