#include "solar/core/ChatStyle.h"
#include "solar/core/I18n.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cctype>

namespace solar {
namespace {

class LangCommand final : public Command {
public:
    LangCommand() : Command({"lang", {"language"}, "Changes the language Solar speaks in game", "[auto|en|fr|…]"}) {
    }

    void execute(CommandContext &context) override {
        auto &session = context.session();
        const auto accent = chat::accent();
        std::string requested = context.count() > 0 ? context.argument(0) : std::string();
        std::transform(requested.begin(), requested.end(), requested.begin(),
                       [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
        std::string list = "auto";
        for (const auto &language : i18n::languages()) list += ", " + language.code;
        if (requested.empty()) {
            const auto chosen = context.modules().config().language();
            context.reply(accent + trf(session, "Solar speaks {0}. Change it with {1}lang <{2}>.",
                                       {nameOf(session.language()) + (chosen == "auto" ? " (auto)" : ""),
                                        context.prefix(), list}));
            return;
        }
        if (requested != "auto" && i18n::normalize(requested) != requested) {
            context.reply(chat::failure(trf(session, "Unknown language. Choose one of: {0}.", {list})));
            return;
        }
        context.modules().config().setLanguage(requested);
        session.refreshCommands();
        context.reply(chat::success(trf(session, "Solar now speaks {0}.", {nameOf(session.language())})));
    }

private:
    static std::string nameOf(const std::string &code) {
        for (const auto &language : i18n::languages()) {
            if (language.code == code) return language.name;
        }
        return code;
    }
};

SOLAR_COMMAND(LangCommand);

}
}
