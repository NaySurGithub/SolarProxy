#include "solar/hosted/bridge/HostedBridge.h"

#include "solar/core/ChatStyle.h"
#include "solar/hosted/account/HostedAccount.h"
#include "solar/hosted/target/TargetResolver.h"
#include "solar/network/login/DeviceSpoofer.h"
#include "solar/network/net/Target.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <string_view>
#include <utility>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace solar::hosted {
namespace {

constexpr std::string_view kLogCategory = "hosted";
constexpr std::string_view kMappedIpv4Prefix = "::ffff:";

std::string normalizedIp(std::string address) {
    for (auto &character : address) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    if (address.compare(0, kMappedIpv4Prefix.size(), kMappedIpv4Prefix) == 0 &&
        address.find('.') != std::string::npos) {
        address.erase(0, kMappedIpv4Prefix.size());
    }
    return address;
}
constexpr std::chrono::seconds kControlInterval{2};
const std::string kDefaultKickMessage = "You were disconnected by a Solar administrator.";
const std::string kDeviceSeedPrefix = "solar-hosted-device:";

int restartNoticeStep(int remaining) {
    if (remaining > 600) {
        return 300;
    }
    if (remaining > 120) {
        return 60;
    }
    if (remaining > 30) {
        return 30;
    }
    if (remaining > 10) {
        return 10;
    }
    return 1;
}

std::string restartLabel(int seconds) {
    if (seconds >= 60 && seconds % 60 == 0) {
        const int minutes = seconds / 60;
        return std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes");
    }
    return std::to_string(seconds) + " seconds";
}

std::function<void(ClientData &)> hostedClientData(const std::string &profileId, const std::string &xuid) {
    DeviceIdentity identity;
    identity.profile = findDeviceProfile(profileId);
    identity.platformOnlineId = xuid;
    if (identity.spoofed()) {
        identity.deviceId = deterministicDeviceId(identity.profile.deviceOS,
                                                  kDeviceSeedPrefix + identity.profile.id + ":" + xuid);
    }
    return [identity](ClientData &data) {
        identity.apply(data);
    };
}

}

struct HostedConnection {
    Reservation reservation;
    std::shared_ptr<HostedAccount> account;
    std::unique_ptr<MultiplayerSessionDirectory> friendSession;
    std::string displayName;
    std::atomic<bool> consumed{false};
    std::atomic<bool> transferPending{false};
};

class HostedSessionDelegate final : public SessionDelegate {
public:
    HostedSessionDelegate(HostedBridge &bridge, std::shared_ptr<HostedConnection> connection)
        : bridge_(bridge), connection_(std::move(connection)) {
    }

    void onRelaying(Session &session) override {
        bridge_.onRelaying(session, *connection_);
    }

    bool onBeforeRelay(Session &session, std::string &rejection) override {
        return bridge_.onBeforeRelay(session, *connection_, rejection);
    }

    bool onServerTransfer(Session &session, const std::string &host, uint16_t port) override {
        return bridge_.onServerTransfer(session, *connection_, host, port);
    }

    void onReconnectCompleted(Session &session) override {
        bridge_.sessionLog_.event(std::to_string(session.id()), "reconnect");
    }

    void onClosed(Session &session, bool relayed, const std::string &cause) override {
        bridge_.onClosed(session, *connection_, relayed, cause);
    }

private:
    HostedBridge &bridge_;
    std::shared_ptr<HostedConnection> connection_;
};

HostedBridge::HostedBridge(const HostedConfig &config, SessionStore &store, CustomPackService &customPacks,
                           SessionLog &sessionLog, SolarPacks solarPacks, const Logger &logger)
    : config_(config),
      store_(store),
      customPacks_(customPacks),
      sessionLog_(sessionLog),
      solarPacks_(std::move(solarPacks)),
      logger_(logger) {
    const auto publicTarget = Target::parse(config_.publicAddress, Transport::RakNet);
    publicHost_ = publicTarget.host;
    publicPort_ = publicTarget.port;
}

HostedBridge::~HostedBridge() {
    stop();
}

SessionResolver HostedBridge::resolver() {
    return [this](Session &session, SessionOptions &options, std::string &rejection) {
        return resolve(session, options, rejection);
    };
}

void HostedBridge::attach(Proxy &proxy) {
    proxy_ = &proxy;
}

void HostedBridge::start() {
    controlThread_ = std::thread([this] {
        controlLoop();
    });
}

void HostedBridge::stop() {
    {
        std::lock_guard<std::mutex> lock(controlMutex_);
        stopping_.store(true);
        restartGeneration_.fetch_add(1);
    }
    controlWake_.notify_all();
    if (controlThread_.joinable()) {
        controlThread_.join();
    }
    if (restartThread_.joinable()) {
        restartThread_.join();
    }
}

bool HostedBridge::resolve(Session &session, SessionOptions &options, std::string &rejection) {
    const auto &identity = session.identity();
    if (identity.mXuid.empty()) {
        rejection = "You must be signed in to a Microsoft account.";
        return false;
    }
    if (session.address().empty()) {
        rejection = "Solar could not determine your network address.";
        return false;
    }
    const auto ip = normalizedIp(session.address());
    std::optional<Reservation> reservation;
    try {
        reservation = store_.acquire(ip, identity.mXuid);
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, std::string("Could not reserve a hosted session: ") + error.what());
        rejection = "Solar could not reach its database. Try again in a moment.";
        return false;
    }
    if (!reservation) {
        logger_.info(kLogCategory, "No claimed reservation for xuid " + identity.mXuid + " from " + ip);
        rejection = "No valid Solar connection was found. Generate a new code on the website, then join through the "
                    "gateway.";
        return false;
    }

    auto connection = std::make_shared<HostedConnection>();
    connection->reservation = *reservation;
    connection->displayName = identity.mDisplayName;
    try {
        const auto accountId = reservation->minecraftAccountId;
        connection->account = std::make_shared<HostedAccount>(
            config_.dataDirectory / "accounts", reservation->id, store_.refreshToken(*reservation),
            [this, accountId](const std::string &refreshToken) {
                store_.saveRefreshToken(accountId, refreshToken);
            });
        auto target = resolveTarget(reservation->targetAddress, connection->account->authentication(),
                                    {session.protocolVersion(), session.gameVersion()}, &stopping_);
        connection->reservation.targetAddress = target.address;
        connection->friendSession = std::move(target.friendSession);
        target.applyTo(options);
    } catch (const TargetRejected &error) {
        store_.release(reservation->id);
        rejection = error.what();
        return false;
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, "Hosted session " + reservation->id + " failed to resolve: " + error.what());
        store_.release(reservation->id);
        rejection = "Solar could not prepare your connection. Try again from the website.";
        return false;
    }

    std::vector<std::shared_ptr<const ResourcePack>> custom;
    try {
        custom = customPacks_.packsFor(reservation->userId);
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, "Custom resource packs unavailable for user " + reservation->userId + ": " +
                                        error.what());
    }
    const auto solarUuids = solarPacks_.uuids();
    custom.erase(std::remove_if(custom.begin(), custom.end(),
                                [&solarUuids](const auto &pack) {
                                    return std::find(solarUuids.begin(), solarUuids.end(), pack->uuid()) !=
                                           solarUuids.end();
                                }),
                 custom.end());

    options.authentication = &connection->account->authentication();
    options.transformClientData = hostedClientData(reservation->deviceProfile, reservation->xuid);
    options.resourcePacks = solarPacks_.stack(custom);
    options.visualsPackUuid = solarPacks_.visualsUuid;
    options.resourcePacksRequired = true;
    options.delegate = std::make_shared<HostedSessionDelegate>(*this, connection);
    options.modules = moduleConfigFor(reservation->userId);
    options.friends = friendsFor(reservation->userId);
    options.waypoints = waypointsFor(reservation->userId);
    options.schematicPlacements = schematicPlacementsFor(reservation->userId);
    try {
        options.schematic = customPacks_.schematicFor(reservation->userId);
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, "Schematic unavailable for user " + reservation->userId + ": " + error.what());
    }
    {
        std::lock_guard<std::mutex> lock(connectionsMutex_);
        connections_[session.id()] = connection;
    }
    logger_.info(kLogCategory, "Hosted session " + reservation->id + " reserved for " + reservation->gamertag +
                                   " towards " + connection->reservation.targetAddress);
    return true;
}

void HostedBridge::onRelaying(Session &session, HostedConnection &connection) {
    const auto &reservation = connection.reservation;
    try {
        store_.consume(reservation.id);
    } catch (const std::exception &error) {
        logger_.warning(kLogCategory, "Hosted session " + reservation.id + " could not be consumed: " + error.what());
        session.disconnect("Your Solar connection is no longer valid. Generate a new code on the website.");
        return;
    }
    connection.consumed.store(true);
    try {
        store_.setPresence(reservation, true);
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, std::string("Could not mark hosted presence online: ") + error.what());
    }
    try {
        connection.account->persistRotation();
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, std::string("Could not save a rotated Microsoft token: ") + error.what());
    }
    sessionLog_.event(std::to_string(session.id()), "connected");
    logger_.info(kLogCategory, "Hosted session " + reservation.id + " active");
}

bool HostedBridge::onBeforeRelay(Session &session, HostedConnection &connection, std::string &rejection) {
    const auto &reservation = connection.reservation;
    return sessionLog_.start(std::to_string(session.id()),
        {reservation.xuid, connection.displayName, reservation.targetAddress, "hosted"},
        [&session](const std::string &reason) { session.disconnect(reason); },
        [&session](bool enforced, const std::vector<std::string> &locked) { session.setPremiumLocks(enforced, locked); },
        rejection);
}

bool HostedBridge::onServerTransfer(Session &session, HostedConnection &connection, const std::string &host,
                                    uint16_t port) {
    const auto address =
        port == 0 ? host : (host.find(':') == std::string::npos ? host : "[" + host + "]") + ":" + std::to_string(port);
    try {
        store_.rearmTransfer(connection.reservation.id, address, connection.reservation.expiresAt);
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, "Could not keep hosted session " + connection.reservation.id +
                                        " for an upstream transfer: " + error.what());
        return true;
    }
    sessionLog_.event(std::to_string(session.id()), "server_transfer", connection.reservation.targetAddress, address);
    connection.transferPending.store(true);
    session.transferPlayer(publicHost_, publicPort_);
    logger_.info(kLogCategory, "Hosted session " + connection.reservation.id + " transferred to " + address +
                                   " through Solar");
    return true;
}

void HostedBridge::onClosed(Session &session, HostedConnection &connection, bool relayed, const std::string &cause) {
    {
        std::lock_guard<std::mutex> lock(connectionsMutex_);
        connections_.erase(session.id());
    }
    const auto &reservation = connection.reservation;
    if (connection.friendSession) {
        std::string ignored;
        connection.friendSession->leave(ignored);
    }
    try {
        store_.setPresence(reservation, false);
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, std::string("Could not mark hosted presence offline: ") + error.what());
    }
    if (!connection.consumed.load() && !connection.transferPending.load()) {
        try {
            store_.release(reservation.id);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, std::string("Could not release hosted session: ") + error.what());
        }
    }
    const auto key = std::to_string(session.id());
    if (!relayed && !cause.empty()) sessionLog_.event(key, "proxy_error", {}, {}, cause);
    sessionLog_.end(key, relayed ? "server_disconnect" : "startup_failed");
    logger_.info(kLogCategory, "Hosted session " + reservation.id + " closed");
}

std::string HostedBridge::userFileName(const std::string &userId) {
    std::string fileName;
    for (const unsigned char character : userId) {
        if (std::isalnum(character) || character == '-' || character == '_') {
            fileName += static_cast<char>(character);
        }
    }
    return fileName;
}

std::shared_ptr<FriendList> HostedBridge::friendsFor(const std::string &userId) {
    const auto fileName = userFileName(userId);
    if (fileName.empty()) {
        return std::make_shared<FriendList>();
    }
    std::lock_guard<std::mutex> lock(moduleConfigsMutex_);
    if (auto existing = friendLists_[fileName].lock()) {
        return existing;
    }
    auto created = std::make_shared<FriendList>(config_.dataDirectory / "friends" / (fileName + ".json"));
    friendLists_[fileName] = created;
    return created;
}

std::shared_ptr<WaypointStore> HostedBridge::waypointsFor(const std::string &userId) {
    const auto fileName = userFileName(userId);
    if (fileName.empty()) {
        return std::make_shared<WaypointStore>();
    }
    std::lock_guard<std::mutex> lock(moduleConfigsMutex_);
    if (auto existing = waypointStores_[fileName].lock()) {
        return existing;
    }
    auto created = std::make_shared<WaypointStore>(config_.dataDirectory / "waypoints" / (fileName + ".json"));
    waypointStores_[fileName] = created;
    return created;
}

std::shared_ptr<SchematicPlacements> HostedBridge::schematicPlacementsFor(const std::string &userId) {
    const auto fileName = userFileName(userId);
    if (fileName.empty()) {
        return std::make_shared<SchematicPlacements>();
    }
    return std::make_shared<SchematicPlacements>(config_.dataDirectory / "schematics" / (fileName + ".json"));
}

std::shared_ptr<ModuleConfig> HostedBridge::moduleConfigFor(const std::string &userId) {
    const auto fileName = userFileName(userId);
    if (fileName.empty()) {
        return std::make_shared<ModuleConfig>();
    }
    std::lock_guard<std::mutex> lock(moduleConfigsMutex_);
    if (auto existing = moduleConfigs_[fileName].lock()) {
        return existing;
    }
    auto created = std::make_shared<ModuleConfig>(config_.dataDirectory / "modules" / (fileName + ".json"));
    moduleConfigs_[fileName] = created;
    return created;
}

bool HostedBridge::waitForControl(std::chrono::milliseconds duration) {
    std::unique_lock<std::mutex> lock(controlMutex_);
    controlWake_.wait_for(lock, duration, [this] {
        return stopping_.load();
    });
    return !stopping_.load();
}

void HostedBridge::controlLoop() {
    while (waitForControl(kControlInterval)) {
        refreshPresence();
        processAdminCommands();
        customPacks_.sweepExpired();
    }
}

void HostedBridge::refreshPresence() {
    std::vector<Reservation> active;
    {
        std::lock_guard<std::mutex> lock(connectionsMutex_);
        for (const auto &[id, connection] : connections_) {
            if (connection->consumed.load()) {
                active.push_back(connection->reservation);
            }
        }
    }
    for (const auto &reservation : active) {
        try {
            store_.setPresence(reservation, true);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, std::string("Could not refresh hosted presence: ") + error.what());
        }
    }
}

void HostedBridge::processAdminCommands() {
    std::vector<AdminCommand> commands;
    try {
        commands = store_.pendingAdminCommands();
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, std::string("Could not read admin commands: ") + error.what());
        return;
    }
    for (const auto &command : commands) {
        runAdminCommand(command);
        try {
            store_.completeAdminCommand(command.id);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, "Could not complete admin command " + command.id + ": " + error.what());
        }
    }
}

void HostedBridge::runAdminCommand(const AdminCommand &command) {
    if (command.type == "kick") {
        kick(command.targetXuid, command.message.empty() ? kDefaultKickMessage : command.message);
    } else if (command.type == "restart_notice") {
        startRestartNotice(command.countdownSeconds);
    } else if (command.type == "free_memory") {
#if defined(__GLIBC__)
        malloc_trim(0);
#endif
    } else {
        logger_.warning(kLogCategory, "Unsupported admin command " + command.type + " (" + command.id + ")");
    }
}

void HostedBridge::kick(const std::string &xuid, const std::string &message) {
    std::set<uint64_t> targets;
    {
        std::lock_guard<std::mutex> lock(connectionsMutex_);
        for (const auto &[id, connection] : connections_) {
            if (connection->reservation.xuid == xuid) {
                targets.insert(id);
            }
        }
    }
    if (proxy_ == nullptr || targets.empty()) {
        return;
    }
    proxy_->forEachSession([&targets, &message](Session &session) {
        if (targets.count(session.id()) != 0) {
            session.disconnect(message);
        }
    });
}

void HostedBridge::broadcast(const std::string &message) {
    if (proxy_ == nullptr) {
        return;
    }
    proxy_->forEachSession([&message](Session &session) {
        if (session.state() == SessionState::Relaying) {
            session.sendMessage(message);
        }
    });
}

void HostedBridge::startRestartNotice(int seconds) {
    if (seconds < 1) {
        return;
    }
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(controlMutex_);
        generation = restartGeneration_.fetch_add(1) + 1;
    }
    controlWake_.notify_all();
    if (restartThread_.joinable()) {
        restartThread_.join();
    }
    restartThread_ = std::thread([this, generation, seconds] {
        restartCountdown(generation, seconds);
    });
}

void HostedBridge::restartCountdown(uint64_t generation, int seconds) {
    int remaining = seconds;
    while (remaining > 0) {
        broadcast(chat::accent() + "Solar Proxy is restarting in " + restartLabel(remaining) + ".");
        const int step = restartNoticeStep(remaining);
        std::unique_lock<std::mutex> lock(controlMutex_);
        const bool interrupted = controlWake_.wait_for(lock, std::chrono::seconds(step), [this, generation] {
            return stopping_.load() || restartGeneration_.load() != generation;
        });
        if (interrupted) {
            return;
        }
        remaining -= step;
    }
    broadcast(chat::accent() + "Solar Proxy restart countdown finished. Waiting for an administrator to restart it.");
}

}
