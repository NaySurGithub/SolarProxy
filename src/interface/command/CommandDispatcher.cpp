#include "solar/interface/command/CommandDispatcher.h"

#include "solar/core/ChatStyle.h"
#include "solar/core/JsonWriter.h"
#include "solar/interface/module/ModuleForm.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/AvailableCommandsPacket.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>

namespace solar {
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

SettingBase *findSetting(Module &module, const std::string &key) {
    const auto wanted = lower(key);
    for (const auto &setting : module.settings()) {
        if (lower(setting->key()) == wanted) {
            return setting.get();
        }
    }
    return nullptr;
}

std::string describeRange(const ModuleContext &context, const SettingBase &setting) {
    switch (setting.type()) {
    case SettingType::Toggle:
        return "on/off";
    case SettingType::Integer:
    case SettingType::Decimal:
        return trf(context, "{0} to {1}", {json_writer::number(setting.minimum()), json_writer::number(setting.maximum())});
    case SettingType::Text:
        return tr(context, "text");
    case SettingType::Choice: {
        std::string list;
        for (const auto &option : setting.options()) {
            list += (list.empty() ? "" : ", ") + option;
        }
        return list;
    }
    }
    return {};
}

std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> parts;
    std::string current;
    for (const char character : text) {
        if (character == separator) {
            parts.push_back(current);
            current.clear();
            continue;
        }
        current += character;
    }
    parts.push_back(current);
    return parts;
}

CommandOverloadData overloadFor(const std::string &command, const std::string &usage, size_t index = 0) {
    const std::string kRest = "...";
    CommandOverloadData overload;
    for (const auto &token : CommandDispatcher::tokenize(usage)) {
        const bool bracketed = token.size() >= 3 && (token.front() == '<' || token.front() == '[');
        const auto inner = bracketed ? token.substr(1, token.size() - 2) : token;
        if (inner.empty()) {
            continue;
        }
        const auto enumName = command + "_" + std::to_string(index) + "_" + std::to_string(overload.mParameters.size());
        CommandParamData parameter;
        parameter.mOptional = bracketed && token.front() == '[';
        if (!bracketed) {
            parameter.mName = inner;
            parameter.mHasEnumData = true;
            parameter.mEnumData.mName = enumName;
            parameter.mEnumData.mValues = {inner};
        } else if (inner.find('|') != std::string::npos) {
            parameter.mName = "mode";
            parameter.mHasEnumData = true;
            parameter.mEnumData.mName = enumName;
            parameter.mEnumData.mValues = split(inner, '|');
        } else if (inner.size() > kRest.size() && inner.compare(inner.size() - kRest.size(), kRest.size(), kRest) == 0) {
            parameter.mName = inner.substr(0, inner.size() - kRest.size());
            parameter.mHasType = true;
            parameter.mType = CommandParamType::RawText;
        } else {
            parameter.mName = inner;
            parameter.mHasType = true;
            parameter.mType = CommandParamType::String;
        }
        overload.mParameters.push_back(std::move(parameter));
    }
    return overload;
}

CommandOverloadData settingsOverload(const std::string &command, const Module &module) {
    CommandOverloadData overload;
    CommandParamData setting;
    setting.mName = "setting";
    setting.mHasEnumData = true;
    setting.mEnumData.mName = command + "_setting";
    for (const auto &entry : module.settings()) {
        setting.mEnumData.mValues.push_back(entry->key());
    }
    overload.mParameters.push_back(std::move(setting));
    CommandParamData value;
    value.mName = "value";
    value.mOptional = true;
    value.mHasType = true;
    value.mType = CommandParamType::RawText;
    overload.mParameters.push_back(std::move(value));
    return overload;
}

CommandData commandData(const std::string &name, const std::string &description) {
    CommandData data;
    data.mName = name;
    data.mDescription = description;
    data.mPermission = CommandPermission::Any;
    return data;
}

}

CommandDispatcher::CommandDispatcher(ModuleContext &session, ModuleHost &modules)
    : session_(session), modules_(modules) {
}

std::vector<std::string> CommandDispatcher::tokenize(const std::string &text) {
    std::vector<std::string> tokens;
    std::string current;
    bool quoted = false;
    bool pending = false;
    for (const char character : text) {
        if (character == '"') {
            quoted = !quoted;
            pending = true;
            continue;
        }
        if (!quoted && std::isspace(static_cast<unsigned char>(character))) {
            if (pending) {
                tokens.push_back(current);
                current.clear();
                pending = false;
            }
            continue;
        }
        current += character;
        pending = true;
    }
    if (pending) {
        tokens.push_back(current);
    }
    return tokens;
}

bool CommandDispatcher::handleChat(const std::string &message) {
    const auto prefix = modules_.config().commandPrefix();
    if (message.size() <= prefix.size() || message.compare(0, prefix.size(), prefix) != 0) {
        return false;
    }
    auto tokens = tokenize(message.substr(prefix.size()));
    if (tokens.empty()) {
        return false;
    }
    const auto name = tokens.front();
    tokens.erase(tokens.begin());
    CommandContext context(session_, modules_, prefix, std::move(tokens));
    try {
        if (auto *command = CommandRegistry::instance().find(name)) {
            try {
                command->execute(context);
            } catch (const CommandUsageError &error) {
                context.error(tr(session_, error.what()) + ". " + tr(session_, "Usage:") + " " + chat::gray() + prefix +
                              command->info().name + " " + command->info().usage);
            }
            return true;
        }
        if (auto *module = modules_.find(name)) {
            runModuleCommand(*module, context);
            return true;
        }
        context.error(trf(session_, "That command does not exist. Use {0} for a list of commands.",
                          {chat::gray() + prefix + "help" + chat::red()}));
    } catch (const std::exception &error) {
        context.error(tr(session_, error.what()));
    }
    return true;
}

bool CommandDispatcher::handleCommandRequest(const std::string &command) {
    const auto start = command.find_first_not_of(" /");
    if (start == std::string::npos) {
        return false;
    }
    return handleChat(command.substr(start));
}

void CommandDispatcher::appendAvailable(AvailableCommandsPacket &packet) const {
    const auto prefix = modules_.config().commandPrefix();
    std::set<std::string> taken;
    for (const auto &existing : packet.mCommands) {
        taken.insert(lower(existing.mName));
    }
    const auto add = [&packet, &taken](CommandData data) {
        if (taken.insert(lower(data.mName)).second) {
            packet.mCommands.push_back(std::move(data));
        }
    };
    const auto withAliases = [&prefix](CommandData &data, const std::vector<std::string> &aliases) {
        if (aliases.empty()) {
            return;
        }
        data.mHasAliases = true;
        data.mAliases.mName = data.mName + "Aliases";
        data.mAliases.mValues.push_back(data.mName);
        for (const auto &alias : aliases) {
            data.mAliases.mValues.push_back(prefix + alias);
        }
    };
    for (const auto &command : CommandRegistry::instance().commands()) {
        const auto &info = command->info();
        auto data = commandData(prefix + info.name, tr(session_, info.description));
        withAliases(data, info.aliases);
        data.mOverloads.push_back(overloadFor(lower(info.name), info.usage));
        add(std::move(data));
    }
    for (auto *module : modules_.modules()) {
        const auto &info = module->info();
        auto data = commandData(prefix + lower(info.name), tr(session_, info.description));
        withAliases(data, info.aliases);
        data.mOverloads.push_back(CommandOverloadData{});
        CommandOverloadData toggle;
        CommandParamData state;
        state.mName = "state";
        state.mOptional = true;
        state.mHasEnumData = true;
        state.mEnumData.mName = lower(info.name) + "_state";
        state.mEnumData.mValues = {"on", "off", "settings"};
        toggle.mParameters.push_back(std::move(state));
        data.mOverloads.push_back(std::move(toggle));
        const auto &usages = module->usages();
        for (size_t index = 0; index < usages.size(); ++index) {
            data.mOverloads.push_back(overloadFor(lower(info.name), usages[index], index));
        }
        if (!module->settings().empty()) {
            data.mOverloads.push_back(settingsOverload(lower(info.name), *module));
        }
        add(std::move(data));
    }
}

void CommandDispatcher::runModuleCommand(Module &module, CommandContext &context) {
    const auto &name = module.info().name;
    if (modules_.requiresPremium(module)) {
        if (context.count() == 1 && lower(context.argument(0)) == "off") {
            if (modules_.setEnabled(module, false)) {
                context.reply(chat::moduleDisabled(name, session_.language()));
            }
        } else {
            context.reply(chat::failure(tr(session_, "This module requires Solar Premium.")));
        }
        return;
    }
    if (context.count() == 0 && module.onForm(session_)) {
        return;
    }
    if (context.count() == 0 && !module.settings().empty()) {
        showModuleForm(session_, modules_, module, context.prefix());
        return;
    }
    if (context.count() == 0) {
        const bool enabled = !modules_.isEnabled(module);
        if (!modules_.setEnabled(module, enabled)) return;
        context.reply(enabled ? chat::moduleEnabled(name, session_.language()) : chat::moduleDisabled(name, session_.language()));
        return;
    }
    const auto first = lower(context.argument(0));
    if (first == "on" || first == "off") {
        const bool enabled = first == "on";
        if (!modules_.setEnabled(module, enabled)) return;
        context.reply(enabled ? chat::moduleEnabled(name, session_.language()) : chat::moduleDisabled(name, session_.language()));
        return;
    }
    if (first == "settings" || first == "?") {
        listSettings(module, context);
        return;
    }
    std::vector<std::string> arguments;
    for (size_t index = 0; index < context.count(); ++index) {
        arguments.push_back(context.argument(index));
    }
    if (module.onCommand(session_, arguments)) {
        return;
    }
    auto *setting = findSetting(module, context.argument(0));
    if (setting == nullptr) {
        context.error(trf(session_, "{0} has no setting {1}. Use {2} to list them.",
                          {name, chat::highlight(context.argument(0)) + chat::red(),
                           chat::gray() + context.prefix() + module.info().id + " settings" + chat::red()}));
        return;
    }
    if (context.count() == 1) {
        context.reply(trf(session_, "{0} is set to {1}",
                          {chat::highlight(tr(session_, setting->label())), chat::highlight(setting->valueText())}));
        return;
    }
    modules_.setSetting(module, *setting, context.joined(1));
    context.reply(chat::settingChanged(setting->label(), setting->valueText(), session_.language()));
}

void CommandDispatcher::listSettings(Module &module, CommandContext &context) {
    const auto accent = chat::accent();
    context.reply(accent + trf(session_, "--{0} Settings--", {module.info().name}) + "\n" + accent +
                  tr(session_, "Description:") + " " + accent + tr(session_, module.info().description));
    if (module.settings().empty()) {
        context.reply(chat::info(tr(session_, "This module has no settings.")));
        return;
    }
    for (const auto &setting : module.settings()) {
        context.reply(accent + "> " + accent + setting->key() + chat::white() + " = " + accent + setting->valueText() +
                      chat::gray() + " (" + describeRange(session_, *setting) + ")");
    }
}

}
