#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/ModuleHost.h"

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace solar {

struct CommandInfo {
    std::string name;
    std::vector<std::string> aliases;
    std::string description;
    std::string usage;
};

class CommandContext {
public:
    CommandContext(ModuleContext &session, ModuleHost &modules, std::string prefix, std::vector<std::string> arguments);

    ModuleContext &session();
    ModuleHost &modules();
    const std::string &prefix() const;
    const std::vector<std::string> &arguments() const;
    size_t count() const;
    const std::string &argument(size_t index) const;
    std::string joined(size_t from) const;

    void reply(const std::string &text);
    void error(const std::string &text);

private:
    ModuleContext &session_;
    ModuleHost &modules_;
    std::string prefix_;
    std::vector<std::string> arguments_;
};

class CommandUsageError : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

class Command {
public:
    explicit Command(CommandInfo info);
    virtual ~Command() = default;

    Command(const Command &) = delete;
    Command &operator=(const Command &) = delete;

    const CommandInfo &info() const;
    virtual void execute(CommandContext &context) = 0;

private:
    CommandInfo info_;
};

class CommandRegistry {
public:
    static CommandRegistry &instance();

    void add(std::unique_ptr<Command> command);
    const std::vector<std::unique_ptr<Command>> &commands() const;
    Command *find(const std::string &nameOrAlias) const;

private:
    std::vector<std::unique_ptr<Command>> commands_;
};

template <class CommandType> class CommandRegistration {
public:
    CommandRegistration() {
        CommandRegistry::instance().add(std::make_unique<CommandType>());
    }
};

}

#define SOLAR_COMMAND_CONCAT_INNER(left, right) left##right
#define SOLAR_COMMAND_CONCAT(left, right) SOLAR_COMMAND_CONCAT_INNER(left, right)

#define SOLAR_COMMAND(CommandType)                                                                                     \
    static const ::solar::CommandRegistration<CommandType> SOLAR_COMMAND_CONCAT(solarCommandRegistration,               \
                                                                                __COUNTER__) {                         \
    }
