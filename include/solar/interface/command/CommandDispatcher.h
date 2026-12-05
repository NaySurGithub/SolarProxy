#pragma once

#include "solar/interface/command/Command.h"

#include <string>
#include <vector>

class AvailableCommandsPacket;

namespace solar {

class CommandDispatcher {
public:
    CommandDispatcher(ModuleContext &session, ModuleHost &modules);

    bool handleChat(const std::string &message);
    bool handleCommandRequest(const std::string &command);
    void appendAvailable(AvailableCommandsPacket &packet) const;

    static std::vector<std::string> tokenize(const std::string &text);

private:
    void runModuleCommand(Module &module, CommandContext &context);
    void listSettings(Module &module, CommandContext &context);

    ModuleContext &session_;
    ModuleHost &modules_;
};

}
