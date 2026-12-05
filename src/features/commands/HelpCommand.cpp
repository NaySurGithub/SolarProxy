#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

class HelpCommand final : public Command {
public:
    HelpCommand()
        : Command({"help", {"?"}, "Lists the commands, or explains one command or module", "[command|module]"}) {
    }

    void execute(CommandContext &context) override {
        if (context.count() == 0) {
            listCommands(context);
            return;
        }
        const auto &name = context.argument(0);
        if (const auto *command = CommandRegistry::instance().find(name)) {
            describeCommand(context, *command);
            return;
        }
        if (const auto *module = ModuleRegistry::instance().find(name)) {
            describeModule(context, module->info());
            return;
        }
        context.error(trf(context.session(), "That command does not exist. Use {0} for a list of commands.",
                          {chat::gray() + context.prefix() + "help" + chat::red()}));
    }

private:
    static void listCommands(CommandContext &context) {
        const auto accent = chat::accent();
        std::string text = accent + "------" + tr(context.session(), "Commands") + "------";
        for (const auto &command : CommandRegistry::instance().commands()) {
            text += "\n" + accent + "> " + accent + command->info().name;
        }
        text += "\n" + accent + "------" + tr(context.session(), "Modules") + "------";
        for (const auto &module : ModuleRegistry::instance().modules()) {
            text += "\n" + accent + "> " + accent + module.info().id;
        }
        text += "\n" + accent +
                trf(context.session(), "Tip: Use {0}help [command] to get information for that command.",
                    {context.prefix()});
        context.reply(text);
    }

    static void describeCommand(CommandContext &context, const Command &command) {
        const auto &info = command.info();
        const auto accent = chat::accent();
        const auto &session = context.session();
        std::string aliases = tr(session, "None");
        if (!info.aliases.empty()) {
            aliases.clear();
            for (const auto &alias : info.aliases) {
                aliases += (aliases.empty() ? "" : ", ") + context.prefix() + alias;
            }
        }
        const auto usage = context.prefix() + info.name + (info.usage.empty() ? "" : " " + info.usage);
        context.reply(accent + "--" + tr(session, "Command Info") + "--\n" +
                      trf(session, "Name: {0}", {context.prefix() + info.name}) + "\n" + accent +
                      trf(session, "Description: {0}", {tr(session, info.description)}) + "\n" + accent +
                      trf(session, "Usage: {0}", {usage}) + "\n" + accent + trf(session, "Aliases: {0}", {aliases}));
    }

    static void describeModule(CommandContext &context, const ModuleInfo &info) {
        const auto &session = context.session();
        const auto accent = chat::accent();
        const auto usage = context.prefix() + info.id + " [on|off|settings|<setting> <value>]";
        context.reply(accent + "--" + tr(session, "Module Info") + "--\n" + trf(session, "Name: {0}", {info.name}) +
                      "\n" + accent + trf(session, "Description: {0}", {tr(session, info.description)}) + "\n" +
                      accent + trf(session, "Category: {0}", {std::string(toString(info.category))}) + "\n" + accent +
                      trf(session, "Usage: {0}", {usage}));
    }
};

SOLAR_COMMAND(HelpCommand);

}
}
