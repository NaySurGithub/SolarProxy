#include "solar/core/ChatStyle.h"
#include "solar/hosted/bridge/HostedBridge.h"
#include "solar/hosted/config/HostedConfig.h"
#include "solar/hosted/database/Database.h"
#include "solar/hosted/database/SessionStore.h"
#include "solar/hosted/logging/HostedLogger.h"
#include "solar/hosted/website/CustomPackService.h"
#include "solar/network/net/Target.h"
#include "solar/network/proxy/Proxy.h"
#include "solar/services/website/Changelog.h"
#include "solar/services/website/PackSync.h"
#include "solar/services/website/SessionLog.h"
#include "solar/services/website/WebsiteClient.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

#if defined(__GLIBC__)
#include <execinfo.h>
#include <unistd.h>
#endif

namespace {

using namespace solar;
using namespace solar::hosted;

constexpr std::string_view kLogCategory = "hosted";
constexpr std::chrono::milliseconds kWaitInterval{100};

std::atomic<bool> interrupted{false};

void onSignal(int) {
    interrupted.store(true);
}

#if defined(__GLIBC__)
void onCrash(int signal) {
    constexpr char kHeader[] = "Solar Hosted crashed, stack:\n";
    ssize_t ignored = write(STDERR_FILENO, kHeader, sizeof(kHeader) - 1);
    (void)ignored;
    void *frames[64];
    const int count = backtrace(frames, 64);
    backtrace_symbols_fd(frames, count, STDERR_FILENO);
    std::signal(signal, SIG_DFL);
    std::raise(signal);
}

void installCrashHandler() {
    void *warmup[1];
    backtrace(warmup, 1);
    for (const int signal : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) {
        std::signal(signal, onCrash);
    }
}
#else
void installCrashHandler() {
}
#endif

std::filesystem::path configPath(int argc, char **argv) {
    std::filesystem::path path = "hosted.json";
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "-config" || argument == "--config") {
            if (index + 1 == argc) {
                throw std::invalid_argument("Flag needs a value: " + argument);
            }
            path = argv[++index];
        } else if (argument.rfind("-config=", 0) == 0 || argument.rfind("--config=", 0) == 0) {
            path = argument.substr(argument.find('=') + 1);
        } else {
            throw std::invalid_argument("Unknown flag: " + argument);
        }
    }
    return path;
}

ProxyOptions buildProxyOptions(const HostedConfig &config, HostedBridge &bridge, const Logger &logger) {
    const auto listen = Target::parse(config.listenAddress, Transport::RakNet);
    ProxyOptions options;
    options.resolveSession = bridge.resolver();
    options.serverName = config.serverName;
    options.motd = config.serverSubName;
    options.listenPort = listen.port;
    options.listenPortV6 = static_cast<uint16_t>(listen.port + 1);
    options.maximumPlayers = config.maximumPlayers;
    options.allowRakNetClients = false;
    options.allowNetherNetClients = true;
    options.logger = logger;
    return options;
}

int run(const HostedConfig &config) {
    chat::setAccent(*chat::colorCodeForName(config.color));
    Changelog::instance().configure(config.websiteUrl);
    Changelog::instance().prefetch();
    std::filesystem::create_directories(config.dataDirectory);
    const auto logger = createHostedLogger(config.dataDirectory, config.logs);
    logger.info(kLogCategory, std::string("Solar Hosted starting, version ") + SOLAR_VERSION);

    Database database(config.database);
    SessionStore store(database, config.sessionSecret);
    const WebsiteClient website(config.websiteUrl, config.sessionSecret);
    SessionLog sessionLog(website, "hosted", logger);
    CustomPackService customPacks(website);
    auto solarPacks = loadSolarPacks(website, config.dataDirectory / "pack", config.packPath, logger);
    for (const auto &pack : solarPacks.stack()) {
        logger.info(kLogCategory, "Solar resource pack loaded: " + pack->name() + " " + pack->version());
    }

    HostedBridge bridge(config, store, customPacks, sessionLog, std::move(solarPacks), logger);
    Proxy proxy(buildProxyOptions(config, bridge, logger));
    bridge.attach(proxy);

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};
    std::exception_ptr failure;
    std::thread worker([&] {
        try {
            proxy.run(stop);
        } catch (...) {
            failure = std::current_exception();
        }
        finished.store(true);
    });
    while (!proxy.isReady() && !finished.load()) {
        std::this_thread::sleep_for(kWaitInterval);
    }
    if (!finished.load()) {
        bridge.start();
        logger.info(kLogCategory, "Solar Hosted ready on " + config.listenAddress + ", public " +
                                      config.publicAddress);
    }
    while (!interrupted.load() && !finished.load()) {
        std::this_thread::sleep_for(kWaitInterval);
    }
    logger.info(kLogCategory, "Shutdown requested");
    stop.store(true);
    worker.join();
    bridge.stop();
    if (failure) {
        std::rethrow_exception(failure);
    }
    logger.info(kLogCategory, "Solar Hosted stopped");
    return 0;
}

}

int main(int argc, char **argv) {
    installCrashHandler();
    try {
        const auto config = HostedConfig::load(configPath(argc, argv));
        return run(config);
    } catch (const std::exception &error) {
        std::cerr << "Solar Hosted: " << error.what() << std::endl;
        return 1;
    }
}
