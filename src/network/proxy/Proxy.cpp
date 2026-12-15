#include "solar/network/proxy/Proxy.h"

#include "Protocol/ProtocolInfo.h"

#include <stdexcept>
#include <string_view>
#include <utility>

namespace solar {
namespace {

constexpr std::string_view kLogCategory = "proxy";
const std::string kServerFullMessage = "disconnectionScreen.serverFull";

class ReadyFlag {
public:
    explicit ReadyFlag(std::atomic<bool> &flag) : flag_(flag) {
        flag_.store(true);
    }

    ~ReadyFlag() {
        flag_.store(false);
    }

    ReadyFlag(const ReadyFlag &) = delete;
    ReadyFlag &operator=(const ReadyFlag &) = delete;

private:
    std::atomic<bool> &flag_;
};

}

Proxy::Proxy(ProxyOptions options) : options_(std::move(options)) {
}

Proxy::~Proxy() {
    stopAllSessions();
}

bool Proxy::isReady() const {
    return ready_.load();
}

uint64_t Proxy::completedSessions() const {
    return completed_.load();
}

size_t Proxy::activeSessions() {
    std::lock_guard<std::mutex> lock(workersMutex_);
    return workers_.size();
}

void Proxy::forEachSession(const std::function<void(Session &)> &visitor) {
    std::lock_guard<std::mutex> lock(workersMutex_);
    for (auto &worker : workers_) {
        if (!worker.finished->load()) {
            visitor(*worker.session);
        }
    }
}

ListenerSettings Proxy::buildListenerSettings() const {
    ListenerSettings settings;
    settings.mServerName = options_.serverName;
    settings.mSubName = options_.motd.empty() ? options_.serverName : options_.motd;
    settings.mLevelName = options_.serverName;
    settings.mProtocolVersion = ProtocolInfo::CURRENT_PROTOCOL;
    settings.mGameVersion = ProtocolInfo::MINECRAFT_VERSION_NETWORK;
    settings.mPort = options_.listenPort;
    settings.mPortV6 = options_.listenPortV6;
    settings.mMaxPlayers = options_.maximumPlayers;
    // NetherNet opens its game UDP socket during WebRTC negotiation.
    settings.mNetherNet = true;
    settings.mRakNet = false;
    settings.mPublishSession = false;
    settings.mDeferResourcePacks = true;
    return settings;
}

void Proxy::run(const std::atomic<bool> &stop) {
    BedrockListener listener;
    std::string error;
    if (!listener.listen(buildListenerSettings(), error)) {
        throw std::runtime_error("Listener startup failed: " + error);
    }
    {
        ReadyFlag ready(ready_);
        options_.logger.info(kLogCategory, "Listening on port " + std::to_string(options_.listenPort));
        acceptLoop(listener, stop);
    }
    stopAllSessions();
    listener.close();
}

void Proxy::acceptLoop(BedrockListener &listener, const std::atomic<bool> &stop) {
    const auto acceptTimeout = static_cast<int>(kAcceptPollInterval.count());
    while (!stop.load() && listener.isListening()) {
        reapFinishedSessions();
        IncomingConnection incoming;
        if (!listener.accept(incoming, acceptTimeout)) {
            continue;
        }
        if (activeSessions() >= static_cast<size_t>(options_.maximumPlayers)) {
            incoming.mConnection->disconnect(kServerFullMessage);
            continue;
        }
        startSession(std::move(incoming));
    }
}

void Proxy::startSession(IncomingConnection incoming) {
    auto session = std::make_shared<Session>(nextSessionId_.fetch_add(1), std::move(incoming), options_.session,
                                             options_.resolveSession, options_.logger);
    auto finished = std::make_shared<std::atomic<bool>>(false);
    std::lock_guard<std::mutex> lock(workersMutex_);
    workers_.push_back({session, finished, std::thread([this, session, finished] {
                            session->run();
                            completed_.fetch_add(1);
                            finished->store(true);
                        })});
}

void Proxy::reapFinishedSessions() {
    std::list<Worker> finished;
    {
        std::lock_guard<std::mutex> lock(workersMutex_);
        for (auto iterator = workers_.begin(); iterator != workers_.end();) {
            if (iterator->finished->load()) {
                finished.splice(finished.end(), workers_, iterator++);
            } else {
                ++iterator;
            }
        }
    }
    for (auto &worker : finished) {
        worker.thread.join();
    }
}

void Proxy::stopAllSessions() {
    std::list<Worker> workers;
    {
        std::lock_guard<std::mutex> lock(workersMutex_);
        for (auto &worker : workers_) {
            worker.session->cancel();
        }
        workers.swap(workers_);
    }
    for (auto &worker : workers) {
        if (worker.thread.joinable()) {
            worker.thread.join();
        }
    }
}

}
