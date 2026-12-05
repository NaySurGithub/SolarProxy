#pragma once

#include "Network/BedrockConnection.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <string>

namespace solar {

struct RelayBudget {
    int maximumPackets = 64;
    size_t maximumBytes = 1024 * 1024;
};

using PacketFilter = std::function<bool(std::string &payload)>;

inline constexpr std::chrono::milliseconds kRelayIdleWait{1};

size_t relayPackets(BedrockConnection &from, BedrockConnection &to, const RelayBudget &budget = {},
                    const PacketFilter &drop = {});

}
