#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <string>

namespace solar {
namespace {

class PaperDoll final : public Module {
public:
    PaperDoll()
        : Module({"paper_doll", "PaperDoll", ModuleCategory::Visual, "Shows your player model on the HUD", false,
                  {"doll"}}),
          positionX_(integer("pos_x", "Position X", 0, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", HudChannel::kGridRows / 2, 0, HudChannel::kGridRows - 1)),
          size_(choice("size", "Size", {"Small", "Medium", "Large"}, "Medium")) {
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::PaperDoll);
    }

    void onTick(ModuleContext &context) override {
        if (!context.world().player().initialized) {
            context.automation().hud.hide(HudSection::PaperDoll);
            return;
        }
        std::string section = "@d" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += size_.value().front();
        context.automation().hud.set(HudSection::PaperDoll, section);
    }

private:
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    ChoiceSetting &size_;
};

SOLAR_MODULE(PaperDoll);

}
}
