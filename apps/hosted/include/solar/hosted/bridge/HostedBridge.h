#pragma once

#include "solar/core/Logger.h"
#include "solar/hosted/config/HostedConfig.h"
#include "solar/hosted/database/SessionStore.h"
#include "solar/hosted/website/CustomPackService.h"
#include "solar/network/packs/ResourcePack.h"
#include "solar/network/proxy/Proxy.h"
#include "solar/services/website/PackSync.h"
#include "solar/services/website/SessionLog.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace solar::hosted {

struct HostedConnection;

class HostedBridge {
public:
    HostedBridge(const HostedConfig &config, SessionStore &store, CustomPackService &customPacks,
                 SessionLog &sessionLog, SolarPacks solarPacks, const Logger &logger);
    ~HostedBridge();

    HostedBridge(const HostedBridge &) = delete;
    HostedBridge &operator=(const HostedBridge &) = delete;

    SessionResolver resolver();
    void attach(Proxy &proxy);
    void start();
    void stop();

private:
    friend class HostedSessionDelegate;

    bool resolve(Session &session, SessionOptions &options, std::string &rejection);
    bool onBeforeRelay(Session &session, HostedConnection &connection, std::string &rejection);
    void onRelaying(Session &session, HostedConnection &connection);
    bool onServerTransfer(Session &session, HostedConnection &connection, const std::string &host, uint16_t port);
    void onClosed(Session &session, HostedConnection &connection, bool relayed, const std::string &cause);

    void controlLoop();
    void refreshPresence();
    void processAdminCommands();
    void runAdminCommand(const AdminCommand &command);
    void kick(const std::string &xuid, const std::string &message);
    void broadcast(const std::string &message);
    void startRestartNotice(int seconds);
    void restartCountdown(uint64_t generation, int seconds);
    bool waitForControl(std::chrono::milliseconds duration);
    std::shared_ptr<ModuleConfig> moduleConfigFor(const std::string &userId);
    std::shared_ptr<FriendList> friendsFor(const std::string &userId);
    std::shared_ptr<WaypointStore> waypointsFor(const std::string &userId);
    std::shared_ptr<SchematicPlacements> schematicPlacementsFor(const std::string &userId);
    static std::string userFileName(const std::string &userId);

    const HostedConfig &config_;
    SessionStore &store_;
    CustomPackService &customPacks_;
    SessionLog &sessionLog_;
    SolarPacks solarPacks_;
    const Logger &logger_;
    Proxy *proxy_ = nullptr;
    std::string publicHost_;
    uint16_t publicPort_ = 0;

    std::mutex connectionsMutex_;
    std::map<uint64_t, std::shared_ptr<HostedConnection>> connections_;

    std::mutex moduleConfigsMutex_;
    std::map<std::string, std::weak_ptr<ModuleConfig>> moduleConfigs_;
    std::map<std::string, std::weak_ptr<FriendList>> friendLists_;
    std::map<std::string, std::weak_ptr<WaypointStore>> waypointStores_;

    std::atomic<bool> stopping_{false};
    std::mutex controlMutex_;
    std::condition_variable controlWake_;
    std::thread controlThread_;
    std::atomic<uint64_t> restartGeneration_{0};
    std::thread restartThread_;
};

}
