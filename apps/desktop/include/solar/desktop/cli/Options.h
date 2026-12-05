#pragma once

#include <string>

namespace solar::desktop {

struct Options {
    std::string local = "0.0.0.0:19132";
    std::string remote;
    std::string transport = "nethernet";
    std::string name = "SolarProxy";
    std::string motd = "Get good @solar-proxy.com";
    std::string device;
    bool showHelp = false;
    bool showVersion = false;

    static Options parse(int argc, char **argv);
    static void printUsage();
};

}
