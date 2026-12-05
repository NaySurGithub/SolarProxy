#include "solar/desktop/account/Account.h"
#include "solar/desktop/cli/Console.h"
#include "solar/desktop/cli/LogConfig.h"
#include "solar/desktop/cli/Options.h"
#include "solar/desktop/device/DeviceMode.h"
#include "solar/desktop/packs/PackLoader.h"
#include "solar/desktop/platform/Paths.h"
#include "solar/desktop/servers/ServerHistory.h"
#include "solar/desktop/servers/ServerMenu.h"
#include "solar/network/proxy/Proxy.h"
#include "solar/services/website/Changelog.h"
#include "solar/services/website/SessionLog.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

using namespace solar;
using namespace solar::desktop;

constexpr std::string_view kLogCategory = "desktop";
constexpr uint16_t kFallbackListenPort = kDefaultBedrockPort + 1;
constexpr std::chrono::milliseconds kWaitInterval{50};
const std::string kSessionLogSource = "desktop";

std::atomic<bool> interrupted{false};

void onSignal(int) {
    interrupted.store(true);
}

class RunningProxy {
public:
    explicit RunningProxy(ProxyOptions options) : proxy_(std::move(options)) {
        thread_ = std::thread([this] {
            try {
                proxy_.run(stop_);
            } catch (...) {
                failure_ = std::current_exception();
            }
            finished_.store(true);
        });
        while (!proxy_.isReady() && !finished_.load()) {
            std::this_thread::sleep_for(kWaitInterval);
        }
        if (finished_.load()) {
            thread_.join();
            rethrowFailure();
            throw std::runtime_error("The proxy stopped before it was ready");
        }
    }

    ~RunningProxy() {
        stop();
    }

    RunningProxy(const RunningProxy &) = delete;
    RunningProxy &operator=(const RunningProxy &) = delete;

    void stop() {
        stop_.store(true);
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    bool finished() const {
        return finished_.load();
    }

    void rethrowFailure() const {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
    }

private:
    Proxy proxy_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> finished_{false};
    std::exception_ptr failure_;
    std::thread thread_;
};

class DesktopSessionDelegate final : public SessionDelegate {
public:
    DesktopSessionDelegate(SessionLog &sessionLog, std::string server)
        : sessionLog_(sessionLog), server_(std::move(server)) {
    }

    bool onBeforeRelay(Session &session, std::string &rejection) override {
        return sessionLog_.start(std::to_string(session.id()),
            {session.identity().mXuid, session.identity().mDisplayName, server_, "desktop"},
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
    }

private:
    SessionLog &sessionLog_;
    const std::string server_;
};

uint16_t listenPort(const std::string &local) {
    return Target::parse(local, Transport::RakNet).port;
}

LoadedPacks loadResourcePacks(const Logger &logger) {
    auto packs = loadPacks(logger);
    for (const auto &pack : packs.stack) {
        logger.info(kLogCategory, "Resource pack loaded: " + pack->name() + " " + pack->version() + " (" +
                                      pack->uuid() + ")");
    }
    return packs;
}

ProxyOptions buildProxyOptions(const Options &options, const std::string &motd, const std::string &remote,
                               const Account &account, const DeviceIdentity &device,
                               std::vector<std::shared_ptr<const ResourcePack>> packs, const Logger &logger,
                               const ResolvedTarget *route) {
    ProxyOptions proxyOptions;
    proxyOptions.allowRakNetClients = options.transport == "raknet";
    proxyOptions.allowNetherNetClients = options.transport == "nethernet";
    if (route) {
        route->applyTo(proxyOptions.session);
    } else {
        resolveServerTarget(remote).applyTo(proxyOptions.session);
    }
    proxyOptions.session.resourcePacks = std::move(packs);
    proxyOptions.session.resourcePacksRequired = true;
    proxyOptions.session.authentication = account.authentication.get();
    proxyOptions.session.transformClientData = [device](ClientData &data) {
        device.apply(data);
    };
    proxyOptions.session.modules = std::make_shared<ModuleConfig>(executableDirectory() / "solar-modules.json");
    proxyOptions.session.friends = std::make_shared<FriendList>(executableDirectory() / "friends.json");
    proxyOptions.session.waypoints = std::make_shared<WaypointStore>(executableDirectory() / "waypoints.json");
    proxyOptions.serverName = options.name;
    proxyOptions.motd = motd;
    proxyOptions.logger = logger;
    return proxyOptions;
}

std::unique_ptr<RunningProxy> startProxy(ProxyOptions options, uint16_t port, const Logger &logger,
                                         uint16_t &boundPort) {
    options.listenPort = port;
    options.listenPortV6 = static_cast<uint16_t>(port + 1);
    try {
        boundPort = port;
        return std::make_unique<RunningProxy>(options);
    } catch (const std::exception &error) {
        if (port != kDefaultBedrockPort) {
            throw;
        }
        logger.warning(kLogCategory, std::string("Primary port unavailable, trying fallback: ") + error.what());
    }
    options.listenPort = kFallbackListenPort;
    options.listenPortV6 = static_cast<uint16_t>(kFallbackListenPort + 1);
    boundPort = kFallbackListenPort;
    return std::make_unique<RunningProxy>(options);
}

void printReady(uint16_t port) {
    console::printLine();
    if (const auto latest = Changelog::instance().updateAvailable(SOLAR_VERSION)) {
        std::cout << "   " << console::kWarning << "Update available: v" << *latest << console::kReset << ' '
                  << console::kMuted << "(running v" << SOLAR_VERSION << ')' << console::kReset << '\n'
                  << "   Download it at " << console::kAccent << "solar-proxy.com" << console::kReset << "\n\n";
    }
    std::cout << "   " << console::kSuccess << "SolarProxy is working." << console::kReset << '\n'
              << "   On this computer: " << console::kAccent << "127.0.0.1:" << port << console::kReset << '\n';
    const auto addresses = localIPv4Addresses();
    for (const auto &address : addresses) {
        std::cout << "   From another device on your network: " << console::kAccent << address << ":" << port
                  << console::kReset << '\n';
    }
    if (addresses.empty()) {
        std::cout << "   From another device, use this computer's LAN address and port " << port << ".\n";
    }
    std::cout << '\n' << std::flush;
}

void waitForShutdown(const RunningProxy &proxy) {
    while (!interrupted.load() && !proxy.finished()) {
        std::this_thread::sleep_for(kWaitInterval);
    }
}

int run(const Options &options) {
    console::printBanner();
    const auto logger = loggerFromEnvironment();
    logger.info(kLogCategory, std::string("SolarProxy starting, version ") + SOLAR_VERSION);
    Changelog::instance().prefetch();

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    const auto account = signIn(executableDirectory() / "account.json", interrupted, logger);
    if (!account.gamertag.empty()) {
        console::printLine("Signed in as " + std::string(console::kAccent) + account.gamertag +
                           std::string(console::kReset));
        console::printLine();
    }

    const auto historyPath = ServerHistory::defaultPath();
    auto history = ServerHistory::load(historyPath);
    std::optional<DeviceIdentity> named;
    if (!options.device.empty()) {
        named = deviceModeNamed(options.device, history);
        if (!named) {
            std::string known = "normal";
            for (const auto &profile : spoofDeviceProfiles()) {
                known += ", " + profile.id;
            }
            console::printLine("Unknown device \"" + options.device + "\". Known devices: " + known);
            return 2;
        }
    }
    auto device = named ? *named : chooseDeviceMode(history);
    device.platformOnlineId = account.xuid;
    console::printLine();

    std::string motd = options.motd;
    std::string remote;
    std::optional<ConnectionSelection> selection;
    if (options.remote.empty()) {
        const auto chosenMotd = chooseMotd(options.motd);
        if (!chosenMotd) {
            return 2;
        }
        motd = *chosenMotd;
        selection = chooseConnection(history, *account.authentication, interrupted);
        if (!selection) {
            return 2;
        }
        remote = selection->target.address;
    } else {
        remote = options.remote;
    }
    if (!selection || selection->rememberServer) {
        if (const auto normalized = normalizeServerAddress(remote)) {
            remote = *normalized;
        }
        history.rememberServer(remote);
    }
    try {
        history.save(historyPath);
    } catch (const std::exception &error) {
        logger.warning(kLogCategory, std::string("Could not save server history: ") + error.what());
    }

    LoadedPacks packs;
    try {
        packs = loadResourcePacks(logger);
    } catch (const std::exception &error) {
        logger.error(kLogCategory, std::string("Could not load the required resource pack: ") + error.what());
        return 1;
    }

    const WebsiteClient website(kDefaultWebsiteUrl, {});
    SessionLog sessionLog(website, kSessionLogSource, logger);
    auto proxyOptions = buildProxyOptions(options, motd, remote, account, device, std::move(packs.stack), logger,
                                         selection ? &selection->target : nullptr);
    proxyOptions.session.visualsPackUuid = packs.visualsUuid;
    proxyOptions.session.delegate = std::make_shared<DesktopSessionDelegate>(sessionLog, remote);

    uint16_t boundPort = 0;
    auto proxy = startProxy(std::move(proxyOptions), listenPort(options.local), logger, boundPort);
    logger.info(kLogCategory, "Relay started on port " + std::to_string(boundPort) + " towards " + remote);
    printReady(boundPort);

    waitForShutdown(*proxy);
    proxy->stop();
    proxy->rethrowFailure();
    logger.info(kLogCategory, "SolarProxy stopped cleanly");
    return 0;
}

}

int main(int argc, char **argv) {
    solar::desktop::console::initialize();
    try {
        const auto options = solar::desktop::Options::parse(argc, argv);
        if (options.showHelp) {
            solar::desktop::Options::printUsage();
            return 0;
        }
        if (options.showVersion) {
            std::cout << SOLAR_VERSION << '\n';
            return 0;
        }
        return run(options);
    } catch (const std::exception &error) {
        std::cerr << "SolarProxy: " << error.what() << std::endl;
        return 1;
    }
}
