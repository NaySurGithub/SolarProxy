#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace solar::hosted {

struct DatabaseConfig {
    std::string host;
    uint16_t port = 3306;
    std::string name;
    std::string username;
    std::string password;
};

struct HostedConfig {
    std::string listenAddress = "0.0.0.0:17567";
    std::string publicAddress = "13.140.129.97:17567";
    std::string serverName = "Solar Proxy";
    std::string serverSubName = "Hosted";
    int maximumPlayers = 100;
    bool logs = false;
    std::filesystem::path dataDirectory = "data";
    std::filesystem::path packPath = "pack";
    std::string color = "orange";
    std::string sessionSecret;
    std::string websiteUrl = "https://solar-proxy.com";
    DatabaseConfig database;

    static HostedConfig load(const std::filesystem::path &path);
    void validate() const;
};

}
