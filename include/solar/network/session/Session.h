#pragma once

#include "solar/interface/command/CommandDispatcher.h"
#include "solar/core/Logger.h"
#include "solar/interface/form/FormManager.h"
#include "solar/interface/module/ModuleConfig.h"
#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/network/net/Target.h"
#include "solar/network/packs/ResourcePack.h"
#include "solar/network/packs/ResourcePackRelay.h"
#include "solar/network/session/ChunkBlobCache.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/WaypointStore.h"
#include "solar/interface/module/SchematicPlacements.h"
#include "solar/game/schematic/Schematic.h"
#include "solar/game/render/ShapeRenderer.h"
#include "solar/network/session/GameRegistry.h"
#include "solar/network/session/RelogState.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"

#include "Network/Client/ClientNetworkSystem.h"
#include "Network/Server/BedrockListener.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class StartGamePacket;

namespace solar {
class DduiClickUi;

class Session;

class SessionDelegate {
public:
    virtual ~SessionDelegate() = default;

    virtual bool onBeforeRelay(Session &session, std::string &rejection);
    virtual void onRelaying(Session &session);
    virtual bool onServerTransfer(Session &session, const std::string &host, uint16_t port);
    virtual void onServerTransferCompleted(Session &session, const std::string &from, const std::string &to);
    virtual void onReconnectCompleted(Session &session);
    virtual void onClosed(Session &session, bool relayed, const std::string &cause);
};

struct SessionOptions {
    Target target;
    unsigned int timeoutMs = 30000;
    MinecraftAuthentication *authentication = nullptr;
    std::shared_ptr<nethernet::Signaling> outboundSignaling;
    std::function<void(ClientData &)> transformClientData;
    std::function<void(ClientConnectionSettings &)> configureConnection;
    std::vector<std::shared_ptr<const ResourcePack>> resourcePacks;
    bool resourcePacksRequired = false;
    std::string visualsPackUuid;
    std::shared_ptr<SessionDelegate> delegate;
    std::shared_ptr<ModuleConfig> modules;
    std::shared_ptr<FriendList> friends;
    std::shared_ptr<WaypointStore> waypoints;
    std::shared_ptr<const LoadedSchematic> schematic;
    std::shared_ptr<SchematicPlacements> schematicPlacements;
    bool joinMessages = true;
};

using SessionResolver =
    std::function<bool(Session &session, SessionOptions &options, std::string &rejectionMessage)>;

enum class SessionState {
    Created,
    Resolving,
    ConnectingTarget,
    Relaying,
    Closing,
    Closed
};

std::string_view toString(SessionState state);

class Session final : public ModuleContext {
public:
    Session(uint64_t id, IncomingConnection incoming, SessionOptions options, SessionResolver resolver,
            const Logger &logger);
    ~Session() override;

    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    void run();
    void cancel();
    void disconnect(const std::string &message);
    void sendMessage(const std::string &message);
    void setPremiumLocks(bool enforced, const std::vector<std::string> &lockedModules);

    void runChatLine(const std::string &line);

    void transferPlayer(const std::string &host, uint16_t port);

    uint64_t id() const;
    SessionState state() const;
    const ClientIdentityData &identity() const override;
    const std::string &address() const;
    int protocolVersion() const;
    const std::string &gameVersion() const;

    void sendToPlayer(const Packet &packet) override;
    void sendToServer(const Packet &packet) override;
    void flushServer() override;
    void message(const std::string &text) override;
    void sendChat(const std::string &text) override;
    bool showDduiClickUi() override;
    void showForm(const CustomForm &form, FormResponse onResponse) override;
    void showMenu(const MenuForm &form, MenuResponse onChoice) override;
    const Logger &logger() const override;
    const World &world() const override;
    Inventory &inventory() override;
    const BlockWorld &blocks() const override;
    Teleporter &teleporter() override;
    BlockInteractor &interactor() override;
    FriendList &friends() override;
    WaypointStore &waypoints() override;
    std::shared_ptr<const LoadedSchematic> schematic() const override;
    SchematicPlacements &schematicPlacements() override;
    std::string serverAddress() const override;
    int pingMs() const override;
    std::string language() const override;
    std::optional<std::string> xboxAuthorization() override;
    Automation &automation() override;
    std::vector<std::string> itemNames() const override;
    ModuleHost *moduleHost() override;
    void refreshCommands() override;
    bool relog() override;

private:
    enum class RelogPhase {
        Idle,
        Countdown,
        Dialing,
        ResetScreen,
        FinalScreen,
        Settling
    };

    ClientConnectionSettings baseTargetSettings(const Target &target, bool transfer = false);
    ClientConnectionSettings buildTargetSettings();
    bool ghostActive();
    void relogTick();
    void startRelog();
    void startRelogDial();
    void attachRelogServer(ClientConnectionResult result);
    void enterFinalScreen();
    void failRelog(const std::string &error);
    void writeRelogCover();
    void enterSeamlessWorld();
    void scheduleRelogShots(bool rising);
    void relogShotsTick();
    void relogCountdownTick();
    void restoreRelogCover();
    void sendTitle(int type, const std::string &text, int stay);
    void deliverRelogPacket(const Packet &packet);
    bool addCustomActorIdentifiers(Tag &root);
    bool autoReconnectEnabled();
    bool holdKickedServer();
    bool holdAfterKick(const std::string &reason);
    void showAutoReconnectForm(std::string reason);
    void autoReconnect();
    void autoReconnectTick();
    std::string encode(const Packet &packet) const;
    void forwardToServer(Packet &packet);
    bool holdUpstream(MinecraftPacketIds id, const std::string &payload);
    void releaseUpstream();
    bool resolve();
    bool connectTarget();
    void startModules();
    void stopModules();
    void relayUntilClosed();
    void disconnectBoth();
    void deliverPendingMessages();
    bool handleClientPacket(std::string &payload);
    bool handleServerPacket(std::string &payload);
    void rememberUpstreamIdentity(const ClientIdentityData &upstream);
    bool swapPlayerIdentity(Packet &packet, bool toClient) const;
    bool handleChunkCache(MinecraftPacketIds id, const std::string &payload);
    bool handleChatCommand(MinecraftPacketIds id, const std::string &payload);
    bool handleCommandRequest(MinecraftPacketIds id, const std::string &payload);
    bool handleAvailableCommands(MinecraftPacketIds id, const std::string &payload);
    bool handleFormResponse(MinecraftPacketIds id, const std::string &payload);
    void handlePlayerSpawn(MinecraftPacketIds id);
    void enableServerDisabler();
    void deliverJoinMessages();
    std::string commandPrefix() const;
    bool handleTransfer(MinecraftPacketIds id, const std::string &payload);
    bool processPacket(PacketDirection direction, MinecraftPacketIds id, const std::string &payload,
                       BedrockConnection &from, BedrockConnection &to);
    void setState(SessionState state);
    void synchronizePremiumLocks();

    const uint64_t id_;
    IncomingConnection incoming_;
    World world_;
    Inventory inventory_;
    BlockWorld blocks_;
    ChunkBlobCache chunkCache_;
    Teleporter teleporter_;
    BlockInteractor interactor_;
    BedrockConnection &player_;
    std::unique_ptr<BedrockConnection> server_;
    SessionOptions options_;
    SessionResolver resolver_;
    const Logger &logger_;
    const std::string address_;
    ResourcePackRelay packs_;
    GameRegistry registry_;
    ShapeRenderer shapes_;
    Automation automation_;
    std::unique_ptr<DduiClickUi> dduiClickUi_;
    bool xrayBlocks_ = false;
    std::atomic<bool> cancelled_{false};
    std::string clientLanguage_;
    std::vector<std::string> heldUpstream_;
    std::chrono::steady_clock::time_point upstreamHeldSince_{};
    std::atomic<SessionState> state_{SessionState::Created};
    std::mutex pendingMutex_;
    std::vector<std::string> pendingMessages_;
    std::vector<std::string> pendingChatLines_;
    std::optional<std::string> pendingDisconnect_;
    std::string closeCause_;
    std::optional<std::pair<std::string, uint16_t>> pendingTransfer_;
    FormManager forms_;
    bool spawned_ = false;
    std::optional<std::chrono::steady_clock::time_point> welcomeAt_;
    bool changelogPending_ = false;
    std::unique_ptr<ModuleHost> moduleHost_;
    std::mutex premiumMutex_;
    bool premiumEnforced_ = false;
    std::vector<std::string> premiumLockedModules_;
    uint64_t premiumRevision_ = 0;
    uint64_t appliedPremiumRevision_ = UINT64_MAX;
    std::unique_ptr<CommandDispatcher> commands_;
    std::shared_ptr<Packet> serverCommands_;
    RelogState relogState_;
    RelogPhase relogPhase_ = RelogPhase::Idle;
    bool relogRequested_ = false;
    std::optional<Target> upstreamTransfer_;
    std::string pendingTransferFrom_;
    bool transferring_ = false;
    std::chrono::steady_clock::time_point relogDeadline_{};
    std::chrono::steady_clock::time_point relogStepAt_{};
    struct RelogShot {
        std::chrono::steady_clock::time_point at;
        float height = 0.0f;
    };
    std::vector<RelogShot> relogShots_;
    int relogSecondsLeft_ = 0;
    std::future<ClientConnectionResult> relogDial_;
    std::unique_ptr<BedrockConnection> relogServer_;
    std::shared_ptr<StartGamePacket> relogStartGame_;
    uint32_t relogFinalScreen_ = 0;
    bool dropRelogDimensionData_ = false;
    bool kicked_ = false;
    uint64_t autoReconnectGeneration_ = 0;
    uint32_t autoReconnectFormId_ = 0;
    std::string autoReconnectFormData_;
    std::optional<std::chrono::steady_clock::time_point> autoReconnectAt_;
    std::optional<std::chrono::steady_clock::time_point> autoReconnectRetryAt_;
    int chunkRadius_ = 0;
    // The proxy signs in with its own account, which may not be the one the game is signed in with. The server
    // knows the player by the proxy account's UUID and XUID, the game by its own: they are swapped in the packets
    // that carry them, or the game takes its own player list entry for someone else's.
    bool identitySwap_ = false;
    std::string clientUuid_;
    std::string upstreamUuid_;
    std::string clientXuid_;
    std::string upstreamXuid_;
    std::set<int> decodeFailures_;
};

}
