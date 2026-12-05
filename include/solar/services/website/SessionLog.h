#pragma once

#include "solar/core/Logger.h"
#include "solar/services/website/WebsiteClient.h"

#include <condition_variable>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace solar {

struct SessionLogEntry {
    std::string xuid;
    std::string name;
    std::string server;
    std::string platform;
};

class SessionLog {
public:
    SessionLog(const WebsiteClient &website, std::string source, const Logger &logger);
    ~SessionLog();

    SessionLog(const SessionLog &) = delete;
    SessionLog &operator=(const SessionLog &) = delete;

    bool start(const std::string &key, const SessionLogEntry &entry,
               std::function<void(const std::string &)> onKick,
               std::function<void(bool, const std::vector<std::string> &)> onPremiumAccess,
               std::string &rejection);
    void event(const std::string &key, const std::string &type, const std::string &fromServer = {},
               const std::string &toServer = {}, const std::string &message = {});
    void end(const std::string &key, const std::string &reason);

private:
    enum class OpenResult { Opened, Refused, Unavailable };
    struct Opened {
        std::string sessionId;
        std::string token;
        bool premiumEnforced = false;
        std::vector<std::string> premiumLockedModules;
    };
    struct ActiveSession {
        std::string sessionId;
        std::string token;
        SessionLogEntry entry;
        std::function<void(const std::string &)> onKick;
        std::function<void(bool, const std::vector<std::string> &)> onPremiumAccess;
        std::chrono::steady_clock::time_point nextHeartbeat;
        bool connected = false;
    };

    OpenResult open(const SessionLogEntry &entry, Opened &opened, std::string &reason);
    void retryOpen(const std::string &key, const SessionLogEntry &entry);
    void enqueue(std::function<void()> task);
    void work();
    void sendEvent(const ActiveSession &session, const std::string &type, const std::string &fromServer,
                   const std::string &toServer, const std::string &message);
    void heartbeat(const std::string &key, const std::string &sessionId, const std::string &token);

    const WebsiteClient &website_;
    const std::string source_;
    const Logger &logger_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> tasks_;
    std::map<std::string, ActiveSession> sessions_;
    bool stopping_ = false;
    std::thread worker_;
};

}
