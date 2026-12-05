#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

namespace solar {

struct EndpointStatus {
    std::string name;
    std::string level;
    std::string version;
    int protocol = 0;
    int players = 0;
    int maxPlayers = 0;
};

std::string endpointUrl(const std::string &host, uint16_t port, bool secure = false);

std::optional<EndpointStatus> queryEndpoint(const std::string &endpoint, int timeoutMs,
                                            const std::atomic<bool> *cancel = nullptr);

struct EndpointProbe {
    std::string url;
    EndpointStatus status;
};

std::optional<EndpointProbe> probeNetherNetEndpoint(const std::string &host, uint16_t port, int timeoutMs,
                                                    const std::atomic<bool> *cancel = nullptr);

std::optional<std::string> findNetherNetEndpoint(const std::string &host, uint16_t port,
                                                  const std::atomic<bool> *cancel = nullptr);

}
