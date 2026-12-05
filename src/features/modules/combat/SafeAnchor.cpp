#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class SafeAnchor final : public Module {
public:
    SafeAnchor()
        : Module({"safe_anchor", "SafeAnchor", ModuleCategory::Combat,
                  "Places a glowstone between you and the anchor before it is set off.", false, {"sanchor"}}) {
    }

    void onEnable(ModuleContext &context) override {
        locked_ = !moduleEnabled(context, "anchor_aura");
        if (locked_) {
            context.message(chat::red() + trf(context, "{0} needs {1} enabled. Turn it on first with {2}.",
                                             {"SafeAnchor", "AnchorAura", chat::code('6') + ".anchoraura" + chat::red()}));
        }
    }

    void onTick(ModuleContext &context) override {
        if (!locked_) {
            return;
        }
        locked_ = false;
        if (auto *host = context.moduleHost()) {
            host->setEnabled(*this, false);
        }
    }

private:
    bool locked_ = false;
};

SOLAR_MODULE(SafeAnchor);

}
}
