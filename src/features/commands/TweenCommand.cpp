#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Teleporter.h"
#include "solar/interface/module/Translate.h"

#include <stdexcept>

namespace solar {
namespace {

constexpr const char *kDefaultInfo = SOLAR_TEXT("These settings apply to Tween and Safe Tween globally.");

std::string plain(double value) {
    std::string text = chat::decimal(value, 6);
    text.erase(text.find_last_not_of('0') + 1);
    if (!text.empty() && text.back() == '.') {
        text.pop_back();
    }
    return text;
}

std::optional<double> number(const json::Value &value) {
    if (!value.isString()) {
        return std::nullopt;
    }
    try {
        size_t used = 0;
        const double parsed = std::stod(value.mString, &used);
        return used == value.mString.size() ? std::optional<double>(parsed) : std::nullopt;
    } catch (const std::logic_error &) {
        return std::nullopt;
    }
}

void showTweenForm(ModuleContext &session, const std::string &info) {
    auto &teleporter = session.teleporter();
    CustomForm form("Tween");
    form.label(tr(session, info))
        .input(tr(session, "Blocks per step"), "2", plain(teleporter.tweenStep()))
        .input(tr(session, "Delay between steps (seconds)"), "0.05", plain(teleporter.tweenDelay()));
    session.showForm(form, [&session](const json::Value *values) {
        if (values == nullptr || !values->isArray() || values->mArray.size() < 3) {
            return;
        }
        const auto blocks = number(*values->mArray[1]);
        if (!blocks || *blocks < 0.5) {
            showTweenForm(session, "Blocks per step must be at least 0.5.");
            return;
        }
        const auto delay = number(*values->mArray[2]);
        if (!delay || *delay < 0.01) {
            showTweenForm(session, "Delay must be at least 0.01 seconds.");
            return;
        }
        session.teleporter().setTween(*blocks, *delay);
        session.message(chat::success(tr(session, "Global tween settings updated.")));
    });
}

class TweenCommand final : public Command {
public:
    TweenCommand() : Command({"tween", {}, "Configures global tween movement", ""}) {
    }

    void execute(CommandContext &context) override {
        showTweenForm(context.session(), kDefaultInfo);
    }
};

SOLAR_COMMAND(TweenCommand);

}
}
