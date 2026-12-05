#include "solar/interface/command/Command.h"

#include "solar/core/ChatStyle.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool blank(const std::string &value) {
    return value.find_first_not_of(" \t\r\n") == std::string::npos;
}

}

CommandContext::CommandContext(ModuleContext &session, ModuleHost &modules, std::string prefix,
                               std::vector<std::string> arguments)
    : session_(session), modules_(modules), prefix_(std::move(prefix)), arguments_(std::move(arguments)) {
}

ModuleContext &CommandContext::session() {
    return session_;
}

ModuleHost &CommandContext::modules() {
    return modules_;
}

const std::string &CommandContext::prefix() const {
    return prefix_;
}

const std::vector<std::string> &CommandContext::arguments() const {
    return arguments_;
}

size_t CommandContext::count() const {
    return arguments_.size();
}

const std::string &CommandContext::argument(size_t index) const {
    if (index >= arguments_.size()) {
        throw CommandUsageError("Missing argument");
    }
    return arguments_[index];
}

std::string CommandContext::joined(size_t from) const {
    std::string result;
    for (size_t index = from; index < arguments_.size(); ++index) {
        if (!result.empty()) {
            result += ' ';
        }
        result += arguments_[index];
    }
    return result;
}

void CommandContext::reply(const std::string &text) {
    session_.message(text);
}

void CommandContext::error(const std::string &text) {
    session_.message(chat::failure(text));
}

Command::Command(CommandInfo info) : info_(std::move(info)) {
    if (blank(info_.name)) {
        throw std::logic_error("A command needs a name");
    }
    if (blank(info_.description)) {
        throw std::logic_error("Command " + info_.name + " needs a description");
    }
    info_.name = lower(info_.name);
    for (auto &alias : info_.aliases) {
        alias = lower(alias);
    }
}

const CommandInfo &Command::info() const {
    return info_;
}

CommandRegistry &CommandRegistry::instance() {
    static CommandRegistry registry;
    return registry;
}

void CommandRegistry::add(std::unique_ptr<Command> command) {
    std::vector<std::string> names{command->info().name};
    names.insert(names.end(), command->info().aliases.begin(), command->info().aliases.end());
    for (const auto &name : names) {
        if (find(name) != nullptr) {
            throw std::logic_error("Command name " + name + " is registered twice");
        }
    }
    commands_.push_back(std::move(command));
    std::sort(commands_.begin(), commands_.end(), [](const auto &left, const auto &right) {
        return left->info().name < right->info().name;
    });
}

const std::vector<std::unique_ptr<Command>> &CommandRegistry::commands() const {
    return commands_;
}

Command *CommandRegistry::find(const std::string &nameOrAlias) const {
    const auto key = lower(nameOrAlias);
    for (const auto &command : commands_) {
        const auto &aliases = command->info().aliases;
        if (command->info().name == key || std::find(aliases.begin(), aliases.end(), key) != aliases.end()) {
            return command.get();
        }
    }
    return nullptr;
}

}
