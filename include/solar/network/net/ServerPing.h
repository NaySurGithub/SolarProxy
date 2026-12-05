#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace solar {

struct ServerStatus {
    std::string address;
    bool online = false;
    int64_t latencyMs = 0;
    std::string motd;
    std::string subMotd;
    int playerCount = 0;
    int maxPlayers = 0;
    std::string version;
    std::string error;
};

ServerStatus pingServer(const std::string &address, std::chrono::milliseconds timeout);
std::vector<ServerStatus> pingServers(const std::vector<std::string> &addresses, std::chrono::milliseconds timeout);

std::string localNetworkAddress();

}
