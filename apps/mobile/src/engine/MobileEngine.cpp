#include "solar/mobile/engine/MobileEngine.h"

#include "solar/core/Hash.h"
#include "solar/core/JsonWriter.h"
#include "solar/network/login/DeviceSpoofer.h"
#include "solar/network/net/ServerPing.h"
#include "solar/network/net/Target.h"
#include "solar/network/net/TargetResolver.h"
#include "solar/services/website/Changelog.h"
#include "solar/services/website/PackSync.h"

#include "Core/Json/Json.h"
#include "Network/Auth/XboxLiveConfig.h"
#include "Network/Http/HttpClient.h"
#include "Network/Session/RealmsService.h"
#include "Protocol/ProtocolInfo.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace solar::mobile {
namespace {

constexpr std::string_view kLogCategory = "mobile";
constexpr std::chrono::seconds kPingTimeout{3};
constexpr size_t kMaximumRecentServers = 5;
constexpr uint16_t kListenPort = kDefaultBedrockPort;
constexpr int kSpoofedMaxViewDistance = 32;
constexpr int kSpoofedMemoryTier = 4;
const std::string kXboxRelyingParty = "http://xboxlive.com";
const std::string kStatusName = "Solar Proxy";
#if defined(__ANDROID__)
const std::string kSessionLogSource = "android";
#elif defined(__APPLE__)
const std::string kSessionLogSource = "ios";
#else
const std::string kSessionLogSource = "desktop";
#endif
const std::string kRealmIdPrefix = "realm_id/";
const std::string kFriendXuidPrefix = "friend_xuid/";
const std::string kFriendHandlePrefix = "friend/";

std::filesystem::path settingsPath(const std::filesystem::path &dataDirectory) {
#if defined(__APPLE__)
    if (const char *home = std::getenv("HOME")) {
        return std::filesystem::path(home) / "Library" / "Application Support" / "app_settings.json";
    }
#endif
    return dataDirectory / "config" / "app_settings.json";
}

std::string readFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not read " + path.string());
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

bool equalsIgnoreCase(const std::string &left, const std::string &right) {
    return left.size() == right.size() &&
           std::equal(left.begin(), left.end(), right.begin(), [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
           });
}

std::string normalizeServerAddress(const std::string &address) {
    const auto trimmed = trimmedText(address);
    if (trimmed.empty() || startsWithIgnoreCase(trimmed, kFriendXuidPrefix) ||
        !RealmsService::inviteCode(trimmed).empty() || startsWithIgnoreCase(trimmed, kRealmIdPrefix)) {
        return trimmed;
    }
    try {
        return resolveServerTarget(trimmed).address;
    } catch (const std::exception &) {
        return trimmed;
    }
}

std::vector<std::string> parseStringList(const std::string &payload, const char *key) {
    const auto root = json::parse(payload);
    if (root == nullptr || !root->isObject()) {
        throw std::invalid_argument("Invalid JSON payload");
    }
    std::vector<std::string> values;
    const auto *array = root->get(key);
    if (array == nullptr || !array->isArray()) {
        return values;
    }
    for (const auto &item : array->mArray) {
        if (item->isString()) {
            values.push_back(item->mString);
        }
    }
    return values;
}

std::string statusJson(const ServerStatus &status) {
    json_writer::Object entry;
    entry.string("address", status.address)
        .boolean("online", status.online)
        .number("latencyMs", static_cast<double>(status.latencyMs))
        .string("motd", status.motd)
        .string("subMotd", status.subMotd)
        .number("playerCount", status.playerCount)
        .number("maxPlayers", status.maxPlayers)
        .string("version", status.version);
    if (!status.error.empty()) {
        entry.string("error", status.error);
    }
    return entry.str();
}

class MobileSessionDelegate final : public SessionDelegate {
public:
    MobileSessionDelegate(SessionLog &sessionLog, EventQueue &events, const Logger &logger, std::string server,
                          std::shared_ptr<MinecraftAuthentication> authentication)
        : sessionLog_(sessionLog),
          events_(events),
          logger_(logger),
          server_(std::move(server)),
          authentication_(std::move(authentication)) {
    }

    bool onBeforeRelay(Session &session, std::string &rejection) override {
        return sessionLog_.start(std::to_string(session.id()),
            {session.identity().mXuid, session.identity().mDisplayName, server_, kSessionLogSource},
            [&session](const std::string &reason) { session.disconnect(reason); },
            [&session](bool enforced, const std::vector<std::string> &locked) { session.setPremiumLocks(enforced, locked); },
            rejection);
    }

    void onRelaying(Session &session) override {
        sessionLog_.event(std::to_string(session.id()), "connected");
    }

    void onServerTransferCompleted(Session &session, const std::string &from, const std::string &to) override {
        sessionLog_.event(std::to_string(session.id()), "server_transfer", from, to);
    }

    void onReconnectCompleted(Session &session) override {
        sessionLog_.event(std::to_string(session.id()), "reconnect");
    }

    void onClosed(Session &session, bool relayed, const std::string &cause) override {
        if (!relayed && !cause.empty()) {
            sessionLog_.event(std::to_string(session.id()), "proxy_error", {}, {}, cause);
        }
        sessionLog_.end(std::to_string(session.id()), relayed ? "server_disconnect" : "startup_failed");
        if (!cause.empty()) {
            logger_.info(kLogCategory, "Disconnect: " + cause);
            if (!relayed) {
                events_.publishString("sessionError", cause);
            }
        }
    }

private:
    SessionLog &sessionLog_;
    EventQueue &events_;
    const Logger &logger_;
    const std::string server_;
    const std::shared_ptr<MinecraftAuthentication> authentication_;
};

}

MobileEngine::MobileEngine(std::filesystem::path dataDirectory, std::shared_ptr<CredentialStore> credentialStore)
    : dataDirectory_(std::move(dataDirectory)),
      logger_(Logger::consoleSink(), LogLevel::Info),
      website_(kDefaultWebsiteUrl, {}),
      sessionLog_(website_, kSessionLogSource, logger_),
      settings_(settingsPath(dataDirectory_)),
      moduleConfig_(std::make_shared<ModuleConfig>(dataDirectory_ / "solar-modules.json")),
      friends_(std::make_shared<FriendList>(dataDirectory_ / "friends.json")),
      waypoints_(std::make_shared<WaypointStore>(dataDirectory_ / "waypoints.json")),
      schematicPlacements_(std::make_shared<SchematicPlacements>(dataDirectory_ / "schematics.json")),
      modules_(moduleConfig_),
      customCredentialStore_(std::move(credentialStore)),
      fileCredentialStore_(std::make_shared<FileCredentialStore>(dataDirectory_ / "config" / "solar")),
      accountRegistry_(customCredentialStore_ ? customCredentialStore_
                                              : std::static_pointer_cast<CredentialStore>(fileCredentialStore_)) {
    std::filesystem::create_directories(dataDirectory_);
    Changelog::instance().prefetch();
    migrateLegacyCredentials();
    const auto packPath = dataDirectory_ / "pack";
    std::thread([website = website_, packPath, logger = logger_]() {
        try {
            synchronizePackDirectory(website, packPath, logger);
        } catch (const std::exception &error) {
            logger.warning(kLogCategory, std::string("Resource pack update skipped: ") + error.what());
        }
    }).detach();
    try {
        settings_.update([&packPath](SettingsData &settings) {
            settings.resourcePackPaths = {packPath.generic_string()};
        });
    } catch (const std::exception &error) {
        logger_.warning(kLogCategory, std::string("Could not save settings: ") + error.what());
    }
    try {
        rebuildCustomSkin(settings_.snapshot());
    } catch (const std::exception &error) {
        logger_.warning(kLogCategory, std::string("Stored custom skin is invalid: ") + error.what());
    }
    if (hasCachedToken()) {
        accountRegistry_.ensureCurrent({}, {});
        try { saveCurrentAccountToken(); } catch (const std::exception &error) {
            logger_.warning(kLogCategory, std::string("Account token migration failed: ") + error.what());
        }
    }
}

MobileEngine::~MobileEngine() {
    close();
}

std::shared_ptr<CredentialStore> MobileEngine::credentialStore() {
    std::lock_guard<std::mutex> lock(credentialMutex_);
    if (customCredentialStore_) {
        return customCredentialStore_;
    }
    return fileCredentialStore_;
}

void MobileEngine::setCredentialStore(std::shared_ptr<CredentialStore> store) {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    if (authenticating_.load()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    {
        std::lock_guard<std::mutex> lock(credentialMutex_);
        customCredentialStore_ = std::move(store);
    }
    migrateLegacyCredentials();
    accountRegistry_.setStore(credentialStore());
    resetAuthentication(false);
}

bool MobileEngine::isCredentialKey(const std::string &key) {
    return !key.empty() && std::all_of(key.begin(), key.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
}

void MobileEngine::migrateLegacyCredentials() {
    std::shared_ptr<CredentialStore> secure;
    {
        std::lock_guard<std::mutex> lock(credentialMutex_);
        secure = customCredentialStore_;
    }
    if (!secure) {
        return;
    }
    const auto directory = fileCredentialStore_->pathFor(kOAuthTokenCredential).parent_path();
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error)) {
        return;
    }
    std::vector<std::filesystem::path> files;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        if (it->is_regular_file(error)) {
            files.push_back(it->path());
        }
    }
    size_t migrated = 0;
    for (const auto &path : files) {
        if (path.extension() == ".tmp") {
            std::filesystem::remove(path, error);
            continue;
        }
        const auto key = path.stem().string();
        if (path.extension() != ".json" || !isCredentialKey(key)) {
            continue;
        }
        try {
            const auto data = fileCredentialStore_->load(key);
            if (!data) {
                continue;
            }
            if (key == kOAuthTokenCredential || !secure->load(key)) {
                secure->store(key, *data);
            }
            fileCredentialStore_->remove(key);
            ++migrated;
        } catch (const std::exception &failure) {
            logger_.warning(kLogCategory, "Could not move saved credential \"" + key +
                                              "\" to secure storage: " + failure.what());
        }
    }
    if (migrated != 0) {
        logger_.info(kLogCategory, "Moved " + std::to_string(migrated) + " saved credential(s) to secure storage");
    }
    if (std::filesystem::is_empty(directory, error)) {
        std::filesystem::remove(directory, error);
    }
}

std::optional<std::string> MobileEngine::loadCredential(const std::string &key) {
    try {
        return credentialStore()->load(key);
    } catch (const std::exception &failure) {
        logger_.warning(kLogCategory, "Could not read saved credential \"" + key + "\": " + failure.what());
        return std::nullopt;
    }
}

bool MobileEngine::hasCachedToken() {
    const auto stored = loadCredential(kOAuthTokenCredential);
    if (!stored) {
        return false;
    }
    const auto root = json::parse(*stored);
    const auto *token = root == nullptr ? nullptr : root->get("refresh_token");
    return token != nullptr && !token->string().empty();
}

std::shared_ptr<MinecraftAuthentication> MobileEngine::authentication() {
    std::lock_guard<std::mutex> lock(authMutex_);
    if (!authentication_) {
        authentication_ = std::make_shared<MinecraftAuthentication>(
            XboxLiveConfig::android(), std::string(), ProtocolInfo::MINECRAFT_VERSION_NETWORK);
        auto &live = authentication_->getLiveAuthentication();
        LiveAuthentication::CacheStorage storage;
        storage.load = [this](std::string &data) {
            auto stored = loadCredential(kOAuthTokenCredential);
            if (!stored) return false;
            data = std::move(*stored);
            return true;
        };
        storage.save = [this](const std::string &data) {
            try {
                credentialStore()->store(kOAuthTokenCredential, data);
                return true;
            } catch (const std::exception &failure) {
                logger_.warning(kLogCategory, std::string("Could not save the Microsoft account: ") + failure.what());
                return false;
            }
        };
        storage.clear = [this]() {
            try {
                credentialStore()->remove(kOAuthTokenCredential);
            } catch (const std::exception &failure) {
                logger_.warning(kLogCategory, std::string("Could not delete the Microsoft account: ") + failure.what());
            }
        };
        live.setCacheStorage(storage);
        live.setCancelFlag(&authCancel_);
        live.setDeviceCodeEnabled(false);
        live.setDeviceCodeDetailsCallback([this](const std::string &url, const std::string &code, int lifetime, int interval) {
            events_.publishString("deviceCode", json_writer::Object()
                .string("verification_uri", url).string("user_code", code)
                .number("expires_in", lifetime).number("interval", interval).str());
        });
    }
    return authentication_;
}

void MobileEngine::resetAuthentication(bool forgetToken) {
    {
        std::lock_guard<std::mutex> lock(authMutex_);
        authentication_.reset();
    }
    {
        std::lock_guard<std::mutex> lock(identityMutex_);
        xuid_.clear();
    }
    if (!forgetToken) {
        return;
    }
    fileCredentialStore_->remove(kOAuthTokenCredential);
    try {
        credentialStore()->remove(kOAuthTokenCredential);
    } catch (const std::exception &error) {
        logger_.warning(kLogCategory, std::string("Could not delete the Microsoft account: ") + error.what());
    }
}

void MobileEngine::requireStoppedProxy() {
    std::lock_guard<std::mutex> lock(proxyMutex_);
    if (proxy_) throw std::runtime_error("Stop the proxy before changing the Microsoft account.");
}

void MobileEngine::saveCurrentAccountToken() {
    const auto id = accountRegistry_.currentId();
    if (!id.empty()) {
        if (const auto token = loadCredential(kOAuthTokenCredential)) {
            credentialStore()->store(std::string(kOAuthTokenCredential) + "_" + id, *token);
        }
    }
}

void MobileEngine::prepareAuthentication() {
    requireStoppedProxy();
    if (authenticating_.load()) throw std::runtime_error("Microsoft authentication is already running");
    authCancel_.store(false);
}

void MobileEngine::importAccount(const std::string &refreshToken) {
    if (refreshToken.empty()) throw std::invalid_argument("The website did not return a Microsoft session.");
    authenticate(true, refreshToken);
}

void MobileEngine::authenticate(bool prepared, const std::string &refreshToken) {
    bool expected = false;
    if (!authenticating_.compare_exchange_strong(expected, true)) {
        throw std::runtime_error("Microsoft authentication is already running");
    }
    struct Finish {
        std::atomic<bool> &running;
        std::atomic<bool> &cancel;
        ~Finish() { cancel.store(false); running.store(false); }
    } finish{authenticating_, authCancel_};
    if (!prepared) authCancel_.store(false);
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::defer_lock);
    while (!operation.try_lock()) {
        if (authCancel_.load()) throw std::runtime_error("Microsoft authentication was cancelled");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    requireStoppedProxy();
    if (authCancel_.load()) throw std::runtime_error("Microsoft authentication was cancelled");
    saveCurrentAccountToken();
    const auto previousToken = loadCredential(kOAuthTokenCredential);
    const auto previousAccountId = accountRegistry_.currentId();
    std::string previousXuid;
    {
        std::lock_guard<std::mutex> lock(identityMutex_);
        previousXuid = xuid_;
    }
    resetAuthentication(false);
    if (!refreshToken.empty()) {
        credentialStore()->store(kOAuthTokenCredential, json_writer::Object()
            .string("access_token", "").string("refresh_token", refreshToken).string("token_type", "bearer")
            .number("expiry", 0).str());
    }
    const auto auth = authentication();
    try {
        LiveToken token;
        std::string error;
        if (!auth->getLiveAuthentication().getToken(token, error, refreshToken.empty())) {
            throw std::runtime_error(error.empty() ? "Microsoft authentication failed" : error);
        }
        if (authCancel_.load()) throw std::runtime_error("Microsoft authentication was cancelled");
        const auto identity = resolveIdentity(*auth);
        if (authCancel_.load()) throw std::runtime_error("Microsoft authentication was cancelled");
        accountRegistry_.selectIdentity(identity.mGamerTag, identity.mXuid);
        {
            std::lock_guard<std::mutex> lock(identityMutex_);
            xuid_ = identity.mXuid;
        }
        saveCurrentAccountToken();
        storeAvatar(identity);
        events_.publishString("gamertag", identity.mGamerTag);
        events_.publishBoolean("authenticated", true);
    } catch (...) {
        if (!previousAccountId.empty()) accountRegistry_.select(previousAccountId);
        try {
            if (previousToken) credentialStore()->store(kOAuthTokenCredential, *previousToken);
            else credentialStore()->remove(kOAuthTokenCredential);
        } catch (const std::exception &error) {
            logger_.warning(kLogCategory, std::string("Could not restore the previous account: ") + error.what());
        }
        resetAuthentication(false);
        {
            std::lock_guard<std::mutex> lock(identityMutex_);
            xuid_ = previousXuid;
        }
        throw;
    }
}

XboxLiveToken MobileEngine::resolveIdentity(MinecraftAuthentication &auth) {
    XboxLiveToken token;
    std::string error;
    if (!auth.getXboxLiveAuthentication().requestToken(kXboxRelyingParty, token, error)) {
        throw std::runtime_error("Xbox identity lookup failed: " + error);
    }
    if (token.mXuid.empty() || token.mGamerTag.empty()) {
        throw std::runtime_error("Xbox returned an incomplete profile. Create or complete your Xbox profile and try again.");
    }
    return token;
}

std::string MobileEngine::storeAvatar(const XboxLiveToken &token) {
    HttpResponse response;
    std::string error;
    const auto url = "https://profile.xboxlive.com/users/xuid(" + token.mXuid + ")/profile/settings?settings=GameDisplayPicRaw";
    if (!HttpClient::get(url, {{"Authorization", token.getAuthorizationHeader()}, {"x-xbl-contract-version", "2"},
                               {"Accept", "application/json"}}, response, error, 8000)
        || response.mStatus != 200) {
        const auto reason = error.empty() ? "HTTP " + std::to_string(response.mStatus) + " " + response.mBody.substr(0, 200) : error;
        logger_.warning(kLogCategory, "Xbox profile picture unavailable: " + reason);
        return reason;
    }
    const auto root = json::parse(response.mBody);
    const auto *users = root == nullptr ? nullptr : root->get("profileUsers");
    if (users == nullptr || !users->isArray() || users->mArray.empty()) return "no profile in the response";
    const auto *settings = users->mArray.front()->get("settings");
    if (settings == nullptr || !settings->isArray()) return "no settings in the response";
    for (const auto &setting : settings->mArray) {
        const auto *id = setting->get("id");
        const auto *value = setting->get("value");
        if (id != nullptr && value != nullptr && id->string() == "GameDisplayPicRaw" && !value->string().empty()) {
            accountRegistry_.setAvatar(token.mXuid, value->string());
            return {};
        }
    }
    return "no GameDisplayPicRaw";
}

std::string MobileEngine::refreshAvatar() {
    if (authenticating_.load()) return "busy";
    std::unique_lock<std::mutex> operation(authOperationMutex_);
    if (authenticating_.load()) return "busy";
    if (!hasCachedToken()) return "no saved Microsoft session";
    if (accountRegistry_.currentXuid().empty() || accountRegistry_.currentHasAvatar()) return {};
    try {
        return storeAvatar(resolveIdentity(*authentication()));
    } catch (const std::exception &failure) {
        logger_.warning(kLogCategory, std::string("Xbox profile picture unavailable: ") + failure.what());
        return failure.what();
    }
}

void MobileEngine::cancelAuthentication() {
    authCancel_.store(true);
}

std::string MobileEngine::nextEvent() {
    return events_.next();
}

std::string MobileEngine::authEnvironmentStatus() const {
    return "ready";
}

std::string MobileEngine::accounts() {
    return accountRegistry_.listJson();
}

void MobileEngine::selectAccount(const std::string &id) {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    if (authenticating_.load()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    requireStoppedProxy();
    if (id == accountRegistry_.currentId()) return;
    const auto encoded = accountRegistry_.listJson();
    const auto accounts = json::parse(encoded);
    const bool exists = accounts && std::any_of(accounts->mArray.begin(), accounts->mArray.end(),
        [&id](const auto &entry) { const auto *value = entry->get("id"); return value && value->string() == id; });
    if (!exists) throw std::invalid_argument("Unknown Microsoft account");
    const auto token = credentialStore()->load(std::string(kOAuthTokenCredential) + "_" + id);
    if (!token) throw std::runtime_error("This account needs to be reconnected. Sign in with its Microsoft code again.");
    saveCurrentAccountToken();
    credentialStore()->store(kOAuthTokenCredential, *token);
    accountRegistry_.select(id);
    resetAuthentication(false);
}

void MobileEngine::deleteAccount(const std::string &id) {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    if (authenticating_.load()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    requireStoppedProxy();
    credentialStore()->remove(std::string(kOAuthTokenCredential) + "_" + id);
    if (accountRegistry_.remove(id)) {
        resetAuthentication(true);
    }
}

void MobileEngine::logout() {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    if (authenticating_.load()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    stop();
    resetAuthentication(true);
}

std::string MobileEngine::pingServers(const std::string &payload) {
    std::vector<std::string> servers;
    try {
        servers = parseStringList(payload, "servers");
    } catch (const std::exception &) {
        return "[]";
    }
    std::vector<std::string> targets;
    targets.reserve(servers.size());
    for (const auto &server : servers) {
        targets.push_back(normalizeServerAddress(server));
    }
    const auto results = solar::pingServers(targets, kPingTimeout);
    std::string json = "[";
    for (size_t index = 0; index < results.size(); ++index) {
        auto status = results[index];
        status.address = servers[index];
        json += (index == 0 ? "" : ",") + statusJson(status);
    }
    return json + "]";
}

std::string MobileEngine::friends() {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) return "[]";
    if (authenticating_.load() || !hasCachedToken()) {
        return "[]";
    }
    try {
        MultiplayerSessionDirectory directory(*authentication());
        std::vector<MultiplayerWorld> worlds;
        std::string error;
        if (!directory.queryWorlds(worlds, error)) {
            logger_.warning(kLogCategory, "Friend worlds unavailable: " + error);
            return "[]";
        }
        std::map<std::string, bool> seen;
        std::string json = "[";
        bool first = true;
        for (const auto &world : worlds) {
            const auto owner = world.mOwnerXuid.empty() ? world.mOwnerId : world.mOwnerXuid;
            if (seen[owner + "/" + world.mWorldName]) {
                continue;
            }
            seen[owner + "/" + world.mWorldName] = true;
            const auto entry = json_writer::Object()
                                   .string("HandleID", world.mHandleId)
                                   .string("OwnerID", owner)
                                   .string("HostName", world.mHostName)
                                   .string("WorldName", world.mWorldName)
                                   .string("Version", world.mVersion)
                                   .number("Protocol", world.mProtocol)
                                   .number("MemberCount", world.mMemberCount)
                                   .number("MaxMemberCount", world.mMaxMemberCount)
                                   .str();
            json += (first ? "" : ",") + json_writer::Object().raw("World", entry).str();
            first = false;
        }
        return json + "]";
    } catch (const std::exception &error) {
        logger_.warning(kLogCategory, std::string("Friend worlds unavailable: ") + error.what());
        return "[]";
    }
}

std::string MobileEngine::realms() {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) return "[]";
    if (authenticating_.load() || !hasCachedToken()) {
        return "[]";
    }
    try {
        RealmsService service(*authentication());
        std::vector<RealmDescription> list;
        std::string error;
        if (!service.requestRealms(list, error)) {
            logger_.error(kLogCategory, "Failed getting realms: " + error);
            return "[]";
        }
        std::string json = "[";
        for (size_t index = 0; index < list.size(); ++index) {
            json += (index == 0 ? "" : ",") + json_writer::Object()
                                                  .number("id", static_cast<double>(list[index].mId))
                                                  .string("name", list[index].mName)
                                                  .str();
        }
        return json + "]";
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, std::string("Failed getting realms: ") + error.what());
        return "[]";
    }
}

std::string MobileEngine::localAddress() {
    return localNetworkAddress();
}

void MobileEngine::startServer(const std::string &address) {
    start(TargetKind::Server, address);
}

void MobileEngine::startRealm(const std::string &address) {
    start(TargetKind::Realm, address);
}

void MobileEngine::startFriend(const std::string &address) {
    start(TargetKind::Friend, address);
}

void MobileEngine::start(TargetKind kind, const std::string &address) {
    std::unique_lock<std::mutex> operation(authOperationMutex_, std::try_to_lock);
    if (!operation.owns_lock()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    if (authenticating_.load()) throw std::runtime_error("Wait for Microsoft sign-in to finish or cancel it first.");
    const auto target = trimmedText(address);
    if (target.empty()) {
        throw std::invalid_argument("start target: target address is empty");
    }
    if (!hasCachedToken()) {
        throw std::runtime_error("start target: not authenticated");
    }
    const auto auth = authentication();
    ResolvedTarget resolved;
    try {
        if (kind == TargetKind::Server) {
            resolved = resolveServerTarget(target);
        } else if (kind == TargetKind::Realm) {
            if (startsWithIgnoreCase(target, kRealmIdPrefix)) {
                resolved = resolveRealmById(std::atoll(target.substr(kRealmIdPrefix.size()).c_str()), *auth, &authCancel_);
            } else {
                const auto code = RealmsService::parseInvite(target, true);
                if (code.empty()) {
                    throw TargetRejected("The Realm code is invalid.");
                }
                resolved = resolveRealmByCode(code, *auth, &authCancel_);
            }
        } else if (startsWithIgnoreCase(target, kFriendXuidPrefix)) {
            resolved = resolveFriendByXuid(friendIdentifier(target.substr(kFriendXuidPrefix.size())), *auth, {},
                                           &authCancel_);
        } else if (startsWithIgnoreCase(target, kFriendHandlePrefix)) {
            resolved = resolveFriendByHandle(friendIdentifier(target.substr(kFriendHandlePrefix.size())), *auth, {},
                                             &authCancel_);
        } else {
            throw TargetRejected("The friend world address is invalid.");
        }
    } catch (const TargetRejected &error) {
        throw std::runtime_error(std::string("start target: ") + error.what());
    }
    if (loadResourcePacks().empty()) {
        throw std::runtime_error("start target: bundled resource pack could not be loaded");
    }

    ProxyOptions options;
    options.serverName = kStatusName;
    options.motd = kStatusName;
    options.listenPort = kListenPort;
    options.listenPortV6 = static_cast<uint16_t>(kListenPort + 1);
    options.maximumPlayers = 1;
    options.logger = logger_;
    options.session.authentication = auth.get();
    options.session.transformClientData = [this](ClientData &data) {
        transformClientData(data);
    };
    resolved.applyTo(options.session);
    options.session.resourcePacksRequired = true;
    options.session.modules = moduleConfig_;
    options.session.friends = friends_;
    options.session.waypoints = waypoints_;
    options.session.schematicPlacements = schematicPlacements_;
    options.session.delegate = std::make_shared<MobileSessionDelegate>(sessionLog_, events_, logger_, resolved.address, auth);
    options.resolveSession = [this](Session &, SessionOptions &session, std::string &rejection) {
        session.resourcePacks = loadResourcePacks(&session.visualsPackUuid);
        if (session.resourcePacks.empty()) {
            rejection = "Solar resource pack could not be loaded";
            return false;
        }
        std::lock_guard<std::mutex> lock(schematicMutex_);
        session.schematic = schematic_;
        return true;
    };

    std::lock_guard<std::mutex> lock(proxyMutex_);
    stopProxy();
    friendSession_ = std::move(resolved.friendSession);
    try {
        proxy_ = std::make_unique<ProxyRunner>(std::move(options));
    } catch (const std::exception &error) {
        friendSession_.reset();
        throw std::runtime_error(std::string("start target: ") + error.what());
    }
    targetAddress_ = resolved.address;
    logger_.info(kLogCategory, "Relay started towards " + resolved.address);
}

std::string MobileEngine::proxyStatus() {
    std::lock_guard<std::mutex> lock(proxyMutex_);
    const bool running = proxy_ != nullptr && !proxy_->finished();
    bool connected = false;
    if (running) {
        proxy_->proxy().forEachSession([&connected](Session &session) {
            connected = connected || session.state() == SessionState::Relaying;
        });
    }
    json_writer::Object status;
    status.boolean("running", running)
        .boolean("connected", connected)
        .string("local", running ? localNetworkAddress() + ":" + std::to_string(kListenPort) : "")
        .string("remote", running ? targetAddress_ : "");
    return status.str();
}

void MobileEngine::runChatLine(const std::string &line) {
    const auto text = trimmedText(line);
    if (text.empty()) {
        throw std::invalid_argument("run chat line: the line is empty");
    }
    std::lock_guard<std::mutex> lock(proxyMutex_);
    bool delivered = false;
    if (proxy_ != nullptr && !proxy_->finished()) {
        proxy_->proxy().forEachSession([&delivered, &text](Session &session) {
            if (session.state() == SessionState::Relaying) {
                session.runChatLine(text);
                delivered = true;
            }
        });
    }
    if (!delivered) {
        throw std::runtime_error("run chat line: no player is connected through Solar");
    }
}

void MobileEngine::stopProxy() {
    targetAddress_.clear();
    proxy_.reset();
    if (friendSession_) {
        std::string ignored;
        friendSession_->leave(ignored);
        friendSession_.reset();
    }
}

void MobileEngine::stop() {
    std::lock_guard<std::mutex> lock(proxyMutex_);
    stopProxy();
}

void MobileEngine::close() {
    authCancel_.store(true);
    stop();
}

std::vector<std::shared_ptr<const ResourcePack>> MobileEngine::loadResourcePacks(std::string *visualsUuid) {
    std::vector<std::shared_ptr<const ResourcePack>> packs;
    for (const auto &path : settings_.snapshot().resourcePackPaths) {
        try {
            const auto solar = readSolarPacks(path);
            if (visualsUuid != nullptr && !solar.visualsUuid.empty()) {
                *visualsUuid = solar.visualsUuid;
            }
            for (auto &pack : solar.stack()) {
                const bool duplicate = std::any_of(packs.begin(), packs.end(), [&pack](const auto &existing) {
                    return existing->uuid() == pack->uuid();
                });
                if (duplicate) {
                    logger_.error(kLogCategory, "Duplicate resource pack UUID: " + pack->uuid());
                    continue;
                }
                packs.push_back(std::move(pack));
            }
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, "Failed to read pack " + path + ": " + error.what());
        }
    }
    return packs;
}

void MobileEngine::transformClientData(ClientData &data) {
    std::string xuid;
    {
        std::lock_guard<std::mutex> lock(identityMutex_);
        xuid = xuid_;
    }
    data.mFilterProfanity = true;
    data.mPlatformOnlineId = xuid;
    data.mMaxViewDistance = kSpoofedMaxViewDistance;
    data.mMemoryTier = kSpoofedMemoryTier;
    const auto profile = settings_.snapshot().deviceProfile;
    if (!profile.empty()) {
        applyDeviceOperatingSystem(data, profile, xuid);
    }
    std::lock_guard<std::mutex> lock(skinMutex_);
    if (customSkin_) {
        applyCustomSkin(data, *customSkin_);
    }
}

std::string MobileEngine::deviceProfiles() const {
    return json_writer::stringArray(deviceOperatingSystems());
}

std::string MobileEngine::deviceProfile() {
    return settings_.snapshot().deviceProfile;
}

void MobileEngine::setDeviceProfile(const std::string &name) {
    if (!name.empty() && !isDeviceOperatingSystem(name)) {
        throw std::invalid_argument("set device profile: unknown device \"" + name + "\"");
    }
    settings_.update([&name](SettingsData &settings) {
        settings.deviceProfile = name;
    });
}

std::string MobileEngine::customServers() {
    return json_writer::stringArray(settings_.snapshot().customServers);
}

std::string MobileEngine::recentServers() {
    return json_writer::stringArray(settings_.snapshot().recentServers);
}

void MobileEngine::addCustomServer(const std::string &address) {
    const auto normalized = normalizeServerAddress(address);
    if (normalized.empty()) {
        return;
    }
    settings_.update([&normalized](SettingsData &settings) {
        const bool present = std::any_of(settings.customServers.begin(), settings.customServers.end(),
                                         [&normalized](const std::string &existing) {
                                             return equalsIgnoreCase(existing, normalized);
                                         });
        if (!present) {
            settings.customServers.push_back(normalized);
        }
    });
}

void MobileEngine::removeCustomServer(const std::string &address) {
    const auto trimmed = trimmedText(address);
    settings_.update([&trimmed](SettingsData &settings) {
        auto &servers = settings.customServers;
        servers.erase(std::remove_if(servers.begin(), servers.end(),
                                     [&trimmed](const std::string &existing) {
                                         return equalsIgnoreCase(existing, trimmed);
                                     }),
                      servers.end());
    });
}

void MobileEngine::recordRecentServer(const std::string &address) {
    const auto trimmed = trimmedText(address);
    if (trimmed.empty()) {
        return;
    }
    settings_.update([&trimmed](SettingsData &settings) {
        std::vector<std::string> recent{trimmed};
        for (const auto &existing : settings.recentServers) {
            if (recent.size() == kMaximumRecentServers) {
                break;
            }
            if (!equalsIgnoreCase(existing, trimmed)) {
                recent.push_back(existing);
            }
        }
        settings.recentServers = std::move(recent);
    });
}

void MobileEngine::clearRecentServers() {
    settings_.update([](SettingsData &settings) {
        settings.recentServers.clear();
    });
}

void MobileEngine::rebuildCustomSkin(const SettingsData &settings) {
    std::optional<CustomSkin> rebuilt;
    if (!settings.skinData.empty()) {
        rebuilt = buildCustomSkin(settings.skinData, settings.capeData, settings.geometryData,
                                  settings.skinArmSize == "wide" ? "wide" : "slim", settings.skinGeometryVersion);
    }
    std::lock_guard<std::mutex> lock(skinMutex_);
    customSkin_ = std::move(rebuilt);
}

void MobileEngine::setSkin(const std::string &rgba, const std::string &armSize) {
    auto updated = settings_.snapshot();
    if (rgba.empty()) {
        updated.skinData.clear();
    } else {
        updated.skinData = rgba;
        updated.skinArmSize = armSize == "wide" ? "wide" : "slim";
    }
    rebuildCustomSkin(updated);
    settings_.update([&updated](SettingsData &settings) {
        settings.skinData = updated.skinData;
        settings.skinArmSize = updated.skinArmSize;
    });
}

bool MobileEngine::hasCustomSkin() {
    return !settings_.snapshot().skinData.empty();
}

std::string MobileEngine::skinArmSize() {
    return settings_.snapshot().skinArmSize == "wide" ? "wide" : "slim";
}

std::string MobileEngine::modules() {
    return modules_.modulesJson();
}

bool MobileEngine::modulesAvailable() const {
    return modules_.available();
}

void MobileEngine::setModuleEnabled(const std::string &id, bool enabled) {
    modules_.setEnabled(id, enabled);
}

std::string MobileEngine::moduleSettings(const std::string &id) {
    return modules_.settingsJson(id);
}

void MobileEngine::setModuleSetting(const std::string &id, const std::string &key, const std::string &encoded) {
    modules_.setSetting(id, key, encoded);
}

void MobileEngine::setLanguage(const std::string &code) {
    modules_.setLanguage(code);
}

void MobileEngine::setResourcePackPaths(const std::string &payload) {
    auto paths = parseStringList(payload, "paths");
    settings_.update([&paths](SettingsData &settings) {
        settings.resourcePackPaths = std::move(paths);
    });
}

std::string MobileEngine::resourcePackPaths() {
    const auto paths = settings_.snapshot().resourcePackPaths;
    if (paths.empty()) {
        return "{}";
    }
    return json_writer::Object().raw("paths", json_writer::stringArray(paths)).str();
}

void MobileEngine::setSchematic(const std::string &path, bool legacyGrass) {
    auto loaded = buildSchematic(readFile(path), legacyGrass);
    std::lock_guard<std::mutex> lock(schematicMutex_);
    schematic_ = std::move(loaded);
}

void MobileEngine::clearSchematic() {
    std::lock_guard<std::mutex> lock(schematicMutex_);
    schematic_.reset();
}

std::string MobileEngine::schematicInfo() const {
    std::shared_ptr<const LoadedSchematic> loaded;
    {
        std::lock_guard<std::mutex> lock(schematicMutex_);
        loaded = schematic_;
    }
    if (!loaded) {
        return json_writer::Object().boolean("loaded", false).str();
    }
    const auto &model = *loaded->model;
    const auto size = "[" + json_writer::number(model.size[0]) + "," + json_writer::number(model.size[1]) + "," +
                      json_writer::number(model.size[2]) + "]";
    return json_writer::Object()
        .boolean("loaded", true)
        .raw("size", size)
        .number("blocks", model.blockCount())
        .number("sections", static_cast<double>(model.sections.size()))
        .string("identity", model.identity)
        .str();
}

std::string MobileEngine::validateResourcePack(const std::string &path) const {
    const auto data = readFile(path);
    const auto pack = ResourcePack::fromArchive(data);
    return json_writer::Object()
        .string("uuid", pack->uuid())
        .string("name", pack->name())
        .string("description", pack->description())
        .string("version", pack->version())
        .number("size", static_cast<double>(data.size()))
        .string("sha256", hash::toHex(hash::sha256(data)))
        .str();
}

}
