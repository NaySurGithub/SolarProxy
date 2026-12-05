#pragma once

#include "solar/core/Logger.h"
#include "solar/network/session/Session.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace solar {

struct ProxyOptions {
    SessionOptions session;
    SessionResolver resolveSession;
    std::string serverName = "SolarProxy";
    std::string motd;
    uint16_t listenPort = kDefaultBedrockPort;
    uint16_t listenPortV6 = kDefaultBedrockPort + 1;
    int maximumPlayers = 1;
    bool allowRakNetClients = true;
    bool allowNetherNetClients = true;
    Logger logger;
};

inline constexpr std::chrono::milliseconds kAcceptPollInterval{100};

class Proxy {
public:
    explicit Proxy(ProxyOptions options);
    ~Proxy();

    Proxy(const Proxy &) = delete;
    Proxy &operator=(const Proxy &) = delete;

    void run(const std::atomic<bool> &stop);
    bool isReady() const;
    uint64_t completedSessions() const;
    size_t activeSessions();
    void forEachSession(const std::function<void(Session &)> &visitor);

private:
    struct Worker {
        std::shared_ptr<Session> session;
        std::shared_ptr<std::atomic<bool>> finished;
        std::thread thread;
    };

    ListenerSettings buildListenerSettings() const;
    void acceptLoop(BedrockListener &listener, const std::atomic<bool> &stop);
    void startSession(IncomingConnection incoming);
    void reapFinishedSessions();
    void stopAllSessions();

    ProxyOptions options_;
    std::atomic<bool> ready_{false};
    std::atomic<uint64_t> completed_{0};
    std::atomic<uint64_t> nextSessionId_{1};
    std::mutex workersMutex_;
    std::list<Worker> workers_;
};

}
