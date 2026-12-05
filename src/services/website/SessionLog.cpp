#include "solar/services/website/SessionLog.h"

#include "solar/core/JsonWriter.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string_view>
#include <utility>

namespace solar {
namespace {

constexpr std::string_view kLogCategory = "sessionlog";
constexpr size_t kMaximumNameLength = 48;
constexpr size_t kMaximumServerLength = 255;
constexpr size_t kMaximumPlatformLength = 32;
constexpr size_t kMaximumXuidLength = 20;
constexpr int kSuccessMinimum = 200;
constexpr int kSuccessMaximum = 299;
constexpr std::chrono::seconds kHeartbeatInterval{5};
constexpr std::chrono::seconds kRetryInterval{15};

std::string truncated(const std::string &value, size_t limit) {
    return value.size() > limit ? value.substr(0, limit) : value;
}

bool isValidXuid(const std::string &xuid) {
    return !xuid.empty() && xuid.size() <= kMaximumXuidLength &&
           std::all_of(xuid.begin(), xuid.end(), [](unsigned char character) { return std::isdigit(character); });
}

bool isValidId(const std::string &id) {
    return id.size() == 48 && std::all_of(id.begin(), id.end(), [](unsigned char character) {
        return std::isdigit(character) || (character >= 'a' && character <= 'f');
    });
}

std::string stringField(const std::unique_ptr<json::Value> &root, const char *key) {
    const auto *value = root == nullptr ? nullptr : root->get(key);
    return value == nullptr ? std::string() : value->string();
}

void readPremiumAccess(const std::unique_ptr<json::Value> &root, bool &enforced, std::vector<std::string> &locked) {
    enforced = false;
    locked.clear();
    if (root == nullptr) return;
    if (const auto *value = root->get("premium_enforced")) enforced = value->boolean();
    if (const auto *values = root->get("premium_locked_modules"); values != nullptr && values->isArray()) {
        for (const auto &value : values->mArray) {
            if (value->isString() && value->mString.size() <= 96) locked.push_back(value->mString);
        }
    }
}

std::string sessionPath(const std::string &sessionId, const std::string &suffix) {
    return "/api/v1/sessions/" + sessionId + suffix;
}

}

SessionLog::SessionLog(const WebsiteClient &website, std::string source, const Logger &logger)
    : website_(website), source_(std::move(source)), logger_(logger), worker_([this] { work(); }) {
}

SessionLog::~SessionLog() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    worker_.join();
}

void SessionLog::enqueue(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    wake_.notify_one();
}

void SessionLog::work() {
    for (;;) {
        std::function<void()> task;
        std::string heartbeatKey;
        std::string heartbeatId;
        std::string heartbeatToken;
        std::optional<SessionLogEntry> retryEntry;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait_for(lock, std::chrono::milliseconds(250), [this] {
                return stopping_ || !tasks_.empty();
            });
            if (!tasks_.empty()) {
                task = std::move(tasks_.front());
                tasks_.pop_front();
            } else if (stopping_) {
                return;
            } else {
                const auto now = std::chrono::steady_clock::now();
                for (auto &[key, session] : sessions_) {
                    if (session.nextHeartbeat <= now) {
                        heartbeatKey = key;
                        heartbeatId = session.sessionId;
                        heartbeatToken = session.token;
                        if (heartbeatId.empty()) retryEntry = session.entry;
                        session.nextHeartbeat = now + (heartbeatId.empty() ? kRetryInterval : kHeartbeatInterval);
                        break;
                    }
                }
            }
        }
        try {
            if (task) {
                task();
            } else if (retryEntry) {
                retryOpen(heartbeatKey, *retryEntry);
            } else if (!heartbeatId.empty()) {
                heartbeat(heartbeatKey, heartbeatId, heartbeatToken);
            }
        } catch (const std::exception &error) {
            logger_.debug(kLogCategory, std::string("Session API request failed: ") + error.what());
        }
    }
}

SessionLog::OpenResult SessionLog::open(const SessionLogEntry &entry, Opened &opened, std::string &reason) {
    json_writer::Object body;
    body.string("xuid", entry.xuid)
        .string("name", truncated(entry.name, kMaximumNameLength))
        .string("server", truncated(entry.server, kMaximumServerLength))
        .string("source", source_)
        .string("version", SOLAR_VERSION)
        .string("platform", truncated(entry.platform, kMaximumPlatformLength));
    HttpResponse response;
    try {
        response = website_.postJson("/api/v1/sessions", body.str(),
            website_.signature("solar-session:start:" + source_ + ":" + entry.xuid));
    } catch (const std::exception &error) {
        reason = std::string("website unreachable: ") + error.what();
        return OpenResult::Unavailable;
    }
    if (response.mStatus == 403) {
        const auto root = json::parse(response.mBody);
        reason = stringField(root, "reason");
        if (reason.empty()) reason = stringField(root, "error");
        reason = reason.empty() ? "This player is banned from Solar." : truncated(reason, 240);
        return OpenResult::Refused;
    }
    if (response.mStatus == 429) {
        reason = "Too many Solar connection attempts; try again shortly.";
        return OpenResult::Refused;
    }
    if (response.mStatus < kSuccessMinimum || response.mStatus > kSuccessMaximum) {
        reason = "website answered HTTP " + std::to_string(response.mStatus);
        return OpenResult::Unavailable;
    }
    const auto root = json::parse(response.mBody);
    opened.sessionId = stringField(root, "session_id");
    opened.token = stringField(root, "token");
    if (!isValidId(opened.sessionId) || !isValidId(opened.token)) {
        reason = "website returned an invalid session";
        return OpenResult::Unavailable;
    }
    readPremiumAccess(root, opened.premiumEnforced, opened.premiumLockedModules);
    return OpenResult::Opened;
}

bool SessionLog::start(const std::string &key, const SessionLogEntry &entry,
                       std::function<void(const std::string &)> onKick,
                       std::function<void(bool, const std::vector<std::string> &)> onPremiumAccess,
                       std::string &rejection) {
    if (key.empty() || !isValidXuid(entry.xuid)) {
        rejection = "Solar could not verify your Minecraft account.";
        return false;
    }
    Opened opened;
    std::string reason;
    const auto result = open(entry, opened, reason);
    if (result == OpenResult::Refused) {
        rejection = reason;
        return false;
    }
    if (result == OpenResult::Opened) {
        if (onPremiumAccess) onPremiumAccess(opened.premiumEnforced, opened.premiumLockedModules);
    } else {
        logger_.warning(kLogCategory, "Letting " + entry.name + " in without a Solar session (" + reason +
                                       "); retrying in the background.");
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto &session = sessions_[key];
        session.sessionId = opened.sessionId;
        session.token = opened.token;
        session.entry = entry;
        session.onKick = std::move(onKick);
        session.onPremiumAccess = std::move(onPremiumAccess);
        session.nextHeartbeat = std::chrono::steady_clock::now() +
                                (result == OpenResult::Opened ? kHeartbeatInterval : kRetryInterval);
    }
    wake_.notify_one();
    return true;
}

void SessionLog::retryOpen(const std::string &key, const SessionLogEntry &entry) {
    Opened opened;
    std::string reason;
    const auto result = open(entry, opened, reason);
    std::function<void(const std::string &)> onKick;
    std::function<void(bool, const std::vector<std::string> &)> onPremiumAccess;
    bool connected = false;
    ActiveSession session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sessions_.find(key);
        if (found == sessions_.end() || !found->second.sessionId.empty()) return;
        if (result == OpenResult::Refused) {
            onKick = found->second.onKick;
        } else if (result == OpenResult::Opened) {
            found->second.sessionId = opened.sessionId;
            found->second.token = opened.token;
            found->second.nextHeartbeat = std::chrono::steady_clock::now() + kHeartbeatInterval;
            onPremiumAccess = found->second.onPremiumAccess;
            connected = found->second.connected;
            session = found->second;
        }
    }
    if (result == OpenResult::Refused) {
        if (onKick) onKick(reason);
    } else if (result == OpenResult::Opened) {
        logger_.info(kLogCategory, "Solar session opened late for " + entry.name + ".");
        if (onPremiumAccess) onPremiumAccess(opened.premiumEnforced, opened.premiumLockedModules);
        if (connected) sendEvent(session, "connected", {}, {}, {});
    } else {
        logger_.debug(kLogCategory, "Solar session still unavailable for " + entry.name + " (" + reason + ").");
    }
}

void SessionLog::event(const std::string &key, const std::string &type, const std::string &fromServer,
                       const std::string &toServer, const std::string &message) {
    ActiveSession session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sessions_.find(key);
        if (found == sessions_.end()) return;
        if (type == "connected") found->second.connected = true;
        if (found->second.sessionId.empty()) return;
        session = found->second;
    }
    enqueue([this, session = std::move(session), type, fromServer, toServer, message] {
        sendEvent(session, type, fromServer, toServer, message);
    });
}

void SessionLog::sendEvent(const ActiveSession &session, const std::string &type, const std::string &fromServer,
                           const std::string &toServer, const std::string &message) {
    json_writer::Object event;
    event.string("type", type)
        .string("from_server", truncated(fromServer, kMaximumServerLength))
        .string("to_server", truncated(toServer, kMaximumServerLength))
        .string("message", truncated(message, 255));
    json_writer::Object body;
    body.raw("events", "[" + event.str() + "]");
    const auto response = website_.postJson(sessionPath(session.sessionId, "/events"), body.str(),
                                             {{"Authorization", "Bearer " + session.token}});
    if (response.mStatus < kSuccessMinimum || response.mStatus > kSuccessMaximum) {
        logger_.debug(kLogCategory, type + " event rejected with HTTP " + std::to_string(response.mStatus));
    }
}

void SessionLog::heartbeat(const std::string &key, const std::string &sessionId, const std::string &token) {
    json_writer::Object body;
    const auto response = website_.postJson(sessionPath(sessionId, "/heartbeat"), body.str(),
                                             {{"Authorization", "Bearer " + token}});
    if (response.mStatus < kSuccessMinimum || response.mStatus > kSuccessMaximum) {
        logger_.debug(kLogCategory, "Heartbeat rejected with HTTP " + std::to_string(response.mStatus));
        if (response.mStatus == 401 || response.mStatus == 403 || response.mStatus == 404) {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = sessions_.find(key);
            if (found != sessions_.end() && found->second.sessionId == sessionId && found->second.onKick) {
                found->second.onKick("Solar session authorization was revoked.");
            }
        }
        return;
    }
    const auto root = json::parse(response.mBody);
    const auto *kick = root == nullptr ? nullptr : root->get("kick");
    if (kick != nullptr && kick->boolean()) {
        const auto reason = stringField(root, "reason");
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sessions_.find(key);
        if (found != sessions_.end() && found->second.sessionId == sessionId && found->second.onKick) {
            found->second.onKick(reason.empty() ? "You are banned from Solar." : truncated(reason, 240));
        }
    }
    if (root != nullptr) {
        bool premiumEnforced = false;
        std::vector<std::string> premiumLockedModules;
        readPremiumAccess(root, premiumEnforced, premiumLockedModules);
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sessions_.find(key);
        if (found != sessions_.end() && found->second.sessionId == sessionId && found->second.onPremiumAccess) {
            found->second.onPremiumAccess(premiumEnforced, premiumLockedModules);
        }
    }
}

void SessionLog::end(const std::string &key, const std::string &reason) {
    ActiveSession session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sessions_.find(key);
        if (found == sessions_.end()) return;
        session = std::move(found->second);
        sessions_.erase(found);
    }
    if (session.sessionId.empty()) return;
    enqueue([this, session = std::move(session), reason] {
        json_writer::Object body;
        body.string("reason", reason);
        const auto response = website_.deleteJson(sessionPath(session.sessionId, ""), body.str(),
            {{"Authorization", "Bearer " + session.token}});
        if (response.mStatus < kSuccessMinimum || response.mStatus > kSuccessMaximum) {
            logger_.debug(kLogCategory, "Session close rejected with HTTP " + std::to_string(response.mStatus));
        }
    });
}

}
