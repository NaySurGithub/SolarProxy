#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/Translate.h"

#include <cctype>
#include <stdexcept>
#include <string>

namespace solar {
namespace {

std::string lower(std::string value) {
    for (auto &character : value) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

class FriendsCommand final : public Command {
public:
    FriendsCommand() : Command({"friends", {}, "Manages your friends list", "<add|remove|list> [player]"}) {
    }

    void execute(CommandContext &context) override {
        if (context.count() == 0) {
            throw CommandUsageError("Missing action");
        }
        auto &friends = context.session().friends();
        const auto action = lower(context.argument(0));
        if (action == "list") {
            std::string names;
            for (const auto &name : friends.names()) {
                names += (names.empty() ? "" : ", ") + name;
            }
            context.reply(chat::code('6') + trf(context.session(), "Friends: {0}", {chat::white() + names}));
            return;
        }
        if (action != "add" && action != "remove") {
            throw CommandUsageError("Unknown action");
        }
        if (context.count() < 2) {
            context.error(tr(context.session(), "Please specify a player name."));
            return;
        }
        const auto name = context.joined(1);
        try {
            if (action == "add") {
                if (!friends.add(name)) {
                    context.reply(chat::code('e') +
                                  trf(context.session(), "{0} is already in your friends list.", {name}));
                    return;
                }
                context.reply(chat::code('6') + trf(context.session(), "Added {0} to your friends list!",
                                                    {chat::white() + name + chat::code('6')}));
                return;
            }
            if (!friends.remove(name)) {
                context.reply(chat::code('e') + trf(context.session(), "{0} is not in your friends list.", {name}));
                return;
            }
            context.reply(chat::code('6') + trf(context.session(), "Removed {0} from your friends list!",
                                                {chat::white() + name + chat::code('6')}));
        } catch (const std::exception &error) {
            context.error(trf(context.session(), "Could not save the friends list: {0}", {error.what()}));
        }
    }
};

SOLAR_COMMAND(FriendsCommand);

}
}
