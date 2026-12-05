#include "solar/desktop/cli/Options.h"

#include <iostream>
#include <stdexcept>

namespace solar::desktop {
namespace {

std::string stripDashes(const std::string &argument) {
    const auto start = argument.find_first_not_of('-');
    if (start == 0 || start == std::string::npos || start > 2) {
        throw std::invalid_argument("Unexpected argument: " + argument);
    }
    return argument.substr(start);
}

void assign(Options &options, const std::string &name, const std::string &value) {
    if (name == "local") {
        options.local = value;
    } else if (name == "remote") {
        options.remote = value;
    } else if (name == "transport") {
        if (value != "nethernet" && value != "raknet") {
            throw std::invalid_argument("Transport must be nethernet or raknet");
        }
        options.transport = value;
    } else if (name == "name") {
        options.name = value;
    } else if (name == "motd") {
        options.motd = value;
    } else if (name == "device") {
        options.device = value;
    } else {
        throw std::invalid_argument("Unknown flag: -" + name);
    }
}

}

Options Options::parse(int argc, char **argv) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        auto name = stripDashes(argv[index]);
        if (name == "help" || name == "h") {
            options.showHelp = true;
            continue;
        }
        if (name == "version") {
            options.showVersion = true;
            continue;
        }
        const auto separator = name.find('=');
        if (separator != std::string::npos) {
            assign(options, name.substr(0, separator), name.substr(separator + 1));
            continue;
        }
        if (index + 1 == argc) {
            throw std::invalid_argument("Flag needs a value: -" + name);
        }
        assign(options, name, argv[++index]);
    }
    return options;
}

void Options::printUsage() {
    std::cout << "Usage of SolarProxy:\n"
              << "  --version        print the SolarProxy version\n"
              << "  -local string    local address the proxy listens on (default \"0.0.0.0:19132\")\n"
              << "  -remote string   remote bedrock server address (host:port)\n"
              << "  -transport       inbound transport: nethernet (default) or raknet\n"
              << "  -name string     name shown in the server list (default \"SolarProxy\")\n"
              << "  -motd string     second line shown in the server list (default \"Get good @solar-proxy.com\")\n"
              << "  -device string   device mode without the prompt: normal, or a spoofed device's id or name\n";
}

}
