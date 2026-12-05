#pragma once

#include <cstdint>
#include <string>

namespace solar {

enum class Transport {
    NetherNet,
    RakNet
};

inline constexpr uint16_t kDefaultBedrockPort = 19132;

struct Target {
    Transport transport = Transport::NetherNet;
    std::string host;
    uint16_t port = kDefaultBedrockPort;
    std::string endpoint;

    static Target parse(const std::string &address, Transport transport);
};

}
