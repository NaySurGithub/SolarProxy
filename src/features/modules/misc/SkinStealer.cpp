#include "solar/core/ChatStyle.h"
#include "solar/game/world/Skin.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <string>
#include <vector>

namespace solar {
namespace {

class SkinStealer final : public Module {
public:
    SkinStealer()
        : Module({"skin_stealer", "SkinStealer", ModuleCategory::Misc, "Wears the skin of another player.", false,
                  {"steal", "skin"}}),
          target_(text("target", "Player", "", 64)) {
        setUsages({"<player>"});
        target_.setHint("Name of the player whose skin you wear (start of the name is enough)");
    }

    void onEnable(ModuleContext &context) override {
        wear(context, target_.value());
    }

    void onDisable(ModuleContext &context) override {
        if (worn_ && restoreSkin(context)) {
            context.message(chat::code('6') + tr(context, "Your own skin is back."));
        }
        worn_ = false;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.empty()) {
            return false;
        }
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, target_, arguments.front());
            if (!host->isEnabled(*this)) {
                host->setEnabled(*this, true);
                return true;
            }
        }
        wear(context, arguments.front());
        return true;
    }

private:
    void wear(ModuleContext &context, const std::string &name) {
        if (name.empty()) {
            context.message(chat::failure(tr(context, "Set a player first: .steal <player>")));
            return;
        }
        const auto *player = findListPlayer(context, name);
        if (player == nullptr) {
            context.message(chat::failure(trf(context, "No player named {0} in the player list.", {name})));
            return;
        }
        if (!setSkin(context, player->mSkin)) {
            context.message(chat::failure(tr(context, "Your own player entry is not known yet.")));
            return;
        }
        worn_ = true;
        context.message(chat::code('6') + trf(context, "Now wearing {0}'s skin.", {player->mName}));
    }

    TextSetting &target_;
    bool worn_ = false;
};

SOLAR_MODULE(SkinStealer);

}
}
