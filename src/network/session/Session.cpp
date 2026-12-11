#include "solar/network/session/Session.h"
#include "solar/network/session/RelogRedirect.h"
#include "solar/network/session/RelogTerrain.h"

#include "solar/core/ChatStyle.h"
#include "solar/core/I18n.h"
#include "solar/core/Identifiers.h"
#include "solar/game/world/Combat.h"
#include "solar/interface/module/KillEffects.h"
#include "solar/interface/module/DduiClickUi.h"
#include "solar/interface/module/Notifications.h"
#include "solar/interface/module/Translate.h"
#include "solar/network/login/ClientData.h"
#include "solar/network/login/LoginSkin.h"
#include "solar/network/net/EndpointSignaling.h"
#include "solar/network/net/NetherNetEndpoint.h"
#include "solar/network/net/RemoteAddress.h"
#include "solar/network/session/PacketRelay.h"
#include "solar/network/session/XrayBlocks.h"
#include "solar/services/website/Changelog.h"

#include "Core/Utility/BinaryStream.h"
#include "Network/Auth/MinecraftAuthentication.h"
#include "Network/ConnectionRequest.h"
#include "Protocol/Packets/AvailableActorIdentifiersPacket.h"
#include "Protocol/Packets/AvailableCommandsPacket.h"
#include "Protocol/Packets/AdventureSettingsPacket.h"
#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/CameraPresetsPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/ChunkRadiusUpdatedPacket.h"
#include "Protocol/Packets/ClientCacheBlobStatusPacket.h"
#include "Protocol/Packets/ClientCacheMissResponsePacket.h"
#include "Protocol/Packets/ClientCacheStatusPacket.h"
#include "Protocol/Packets/ClientboundCloseFormPacket.h"
#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/GameRulesChangedPacket.h"
#include "Protocol/Packets/ItemRegistryPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/ModalFormRequestPacket.h"
#include "Protocol/Packets/ModalFormResponsePacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/NetworkChunkPublisherUpdatePacket.h"
#include "Protocol/Packets/PlayStatusPacket.h"
#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/ServerboundLoadingScreenPacket.h"
#include "Protocol/Packets/SetCommandsEnabledPacket.h"
#include "Protocol/Packets/SetDifficultyPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"
#include "Protocol/Packets/SetSpawnPositionPacket.h"
#include "Protocol/Packets/SetTimePacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/TransferPacket.h"
#include "Protocol/Packets/UpdateAbilitiesPacket.h"
#include "Protocol/Packets/UpdateClientInputLocksPacket.h"
#include "Protocol/Packets/UpdatePlayerGameTypePacket.h"
#include "Protocol/ProtocolInfo.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace solar {
namespace {

constexpr size_t kUpstreamReleaseBatch = 64;
constexpr size_t kMaximumHeldUpstream = 20000;
constexpr std::string_view kLogCategory = "session";
const std::string kLifeboatMode = "lifeboat";

bool endsWith(const std::string &value, const std::string &suffix) {
    return value.size() >= suffix.size() && value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool isLifeboatHost(std::string host) {
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return host == "lbsg.net" || host == "lifeboat.games" || endsWith(host, ".lbsg.net") ||
           endsWith(host, ".lifeboat.games");
}

const char *gameTypeName(int32_t gameType) {
    switch (gameType) {
    case 0: return "survival";
    case 1: return "creative";
    case 2: return "adventure";
    case 3: return "survival_viewer";
    case 4: return "creative_viewer";
    case 5: return "default";
    case 6: return "spectator";
    default: return "unknown";
    }
}

bool isGameModeDiagnosticPacket(MinecraftPacketIds id) {
    return id == MinecraftPacketIds::StartGame || id == MinecraftPacketIds::SetPlayerGameType ||
           id == MinecraftPacketIds::UpdatePlayerGameType || id == MinecraftPacketIds::AdventureSettings ||
           id == MinecraftPacketIds::UpdateAbilities;
}

constexpr std::chrono::milliseconds kModuleTickInterval{50};
constexpr std::chrono::milliseconds kClickTickInterval{5};
constexpr std::chrono::milliseconds kDrawInterval{200};
constexpr std::chrono::seconds kWelcomeDelay{1};
const std::string kShutdownReason = "Proxy stopping";
const std::string kSessionEndedReason = "Session ended";
const std::string kRelogReason = "Relogging";
constexpr std::chrono::seconds kRelogDelay{3};
constexpr float kRelogShotHeights[] = {12.0f, 45.0f, 140.0f};
constexpr std::chrono::milliseconds kRelogShotInterval{1000};
constexpr std::chrono::milliseconds kRelogShotDescent{700};
constexpr float kRelogShotEase = 0.6f;
constexpr std::chrono::seconds kRelogLoadingGrace{3};
constexpr std::chrono::milliseconds kRelogSettle{1500};
constexpr std::chrono::seconds kRelogTimeout{40};
constexpr std::chrono::seconds kAutoReconnectDelay{5};
constexpr std::chrono::milliseconds kAutoReconnectRetry{500};
constexpr int kDefaultChunkRadius = 8;
constexpr int kRelogChunkRadius = 3;
constexpr int kCountdownStay = 25;
constexpr int kCoverStay = 1200;
constexpr int kTitleClear = static_cast<int>(SetTitlePacket::Type::Clear);
constexpr int kTitleTitle = static_cast<int>(SetTitlePacket::Type::Title);
constexpr int kTitleTimes = static_cast<int>(SetTitlePacket::Type::Times);
constexpr int32_t kRelogLocks = (1 << 1) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 8) |
                                (1 << 9) | (1 << 10) | (1 << 11) | (1 << 12);

std::vector<std::shared_ptr<Packet>> relogDimensionPackets(uint64_t runtimeId, int32_t dimension,
                                                           const Vector3f &position, uint32_t loadingId) {
    auto camera = std::make_shared<CameraInstructionPacket>();
    camera->mHasClear = true;
    camera->mClear = true;
    auto change = std::make_shared<ChangeDimensionPacket>();
    change->mDimension = dimension;
    change->mPosition = position;
    change->mRespawn = false;
    change->mHasLoadingScreenId = true;
    change->mLoadingScreenId = static_cast<int32_t>(loadingId);
    auto status = std::make_shared<PlayStatusPacket>();
    status->mStatus = PlayStatusPacket::Status::PlayerSpawn;
    auto done = std::make_shared<PlayerActionPacket>();
    done->mRuntimeActorId = static_cast<int64_t>(runtimeId);
    done->mAction = PlayerActionType::DimensionChangeSuccess;
    return {camera, change, status, done};
}

std::vector<std::shared_ptr<Packet>> relogStartPackets(uint64_t runtimeId, const StartGamePacket &data, int radius) {
    const auto &position = data.mPlayerPosition;
    const Vector3i block{static_cast<int>(std::floor(position.x)), static_cast<int>(std::floor(position.y)),
                         static_cast<int>(std::floor(position.z))};
    auto chunkRadius = std::make_shared<ChunkRadiusUpdatedPacket>();
    chunkRadius->mRadius = radius;
    auto publisher = std::make_shared<NetworkChunkPublisherUpdatePacket>();
    publisher->mPosition = block;
    publisher->mRadius = static_cast<uint32_t>(radius) * 16;
    auto move = std::make_shared<MovePlayerPacket>();
    move->mRuntimeActorId = static_cast<int64_t>(runtimeId);
    move->mPosition = position;
    move->mRotation = {data.mRotation.x, data.mRotation.y, data.mRotation.y};
    move->mMode = MovePlayerMode::Respawn;
    auto spawn = std::make_shared<SetSpawnPositionPacket>();
    spawn->mSpawnType = SetSpawnPositionPacket::Type::PlayerSpawn;
    spawn->mBlockPosition = block;
    spawn->mDimensionId = data.mDimensionId;
    spawn->mSpawnPosition = data.mDefaultSpawn;
    auto difficulty = std::make_shared<SetDifficultyPacket>();
    difficulty->mDifficulty = static_cast<uint32_t>(data.mDifficulty);
    auto gameType = std::make_shared<SetPlayerGameTypePacket>();
    gameType->mGamemode = static_cast<int32_t>(data.mPlayerGameType);
    auto commands = std::make_shared<SetCommandsEnabledPacket>();
    commands->mCommandsEnabled = true;
    auto rules = std::make_shared<GameRulesChangedPacket>();
    for (const auto &rule : data.mGamerules) {
        ChangedGameRuleData changed;
        changed.mName = rule.mName;
        changed.mEditable = rule.mEditable;
        changed.mType = static_cast<ChangedGameRuleType>(static_cast<int32_t>(rule.mType));
        changed.mBoolValue = rule.mBoolValue;
        changed.mIntValue = rule.mIntValue;
        changed.mFloatValue = rule.mFloatValue;
        rules->mGameRules.push_back(changed);
    }
    auto time = std::make_shared<SetTimePacket>();
    time->mTime = static_cast<int32_t>(data.mCurrentTick);
    return {chunkRadius, publisher, move, spawn, difficulty, gameType, commands, rules, time};
}

}

bool SessionDelegate::onBeforeRelay(Session &, std::string &) {
    return true;
}

void SessionDelegate::onRelaying(Session &) {
}

bool SessionDelegate::onServerTransfer(Session &, const std::string &, uint16_t) {
    return false;
}

void SessionDelegate::onServerTransferCompleted(Session &, const std::string &, const std::string &) {
}

void SessionDelegate::onReconnectCompleted(Session &) {
}

void SessionDelegate::onClosed(Session &, bool, const std::string &) {
}

std::string_view toString(SessionState state) {
    switch (state) {
    case SessionState::Created:
        return "created";
    case SessionState::Resolving:
        return "resolving";
    case SessionState::ConnectingTarget:
        return "connecting-target";
    case SessionState::Relaying:
        return "relaying";
    case SessionState::Closing:
        return "closing";
    case SessionState::Closed:
        return "closed";
    }
    return "unknown";
}

Session::Session(uint64_t id, IncomingConnection incoming, SessionOptions options, SessionResolver resolver,
                 const Logger &logger)
    : id_(id),
      incoming_(std::move(incoming)),
      world_(incoming_.mIdentity),
      inventory_(*this),
      teleporter_(*this, world_, blocks_),
      interactor_(*this, world_, blocks_),
      player_(*incoming_.mConnection),
      options_(std::move(options)),
      resolver_(std::move(resolver)),
      logger_(logger),
      address_(remoteAddress(player_)),
      packs_(player_, logger) {
    dduiClickUi_ = std::make_unique<DduiClickUi>();
}

Session::~Session() {
    player_.setCodecContext(nullptr);
    player_.close(kSessionEndedReason);
    if (server_ != nullptr) {
        server_->setCodecContext(nullptr);
        server_->close(kSessionEndedReason);
    }
}

uint64_t Session::id() const {
    return id_;
}

SessionState Session::state() const {
    return state_.load();
}

const ClientIdentityData &Session::identity() const {
    return incoming_.mIdentity;
}

const World &Session::world() const {
    return world_;
}

Inventory &Session::inventory() {
    return inventory_;
}

const BlockWorld &Session::blocks() const {
    return blocks_;
}

Teleporter &Session::teleporter() {
    return teleporter_;
}

BlockInteractor &Session::interactor() {
    return interactor_;
}

Automation &Session::automation() {
    return automation_;
}

std::vector<std::string> Session::itemNames() const {
    return registry_.itemNames();
}

FriendList &Session::friends() {
    if (!options_.friends) {
        options_.friends = std::make_shared<FriendList>();
    }
    return *options_.friends;
}

WaypointStore &Session::waypoints() {
    if (!options_.waypoints) {
        options_.waypoints = std::make_shared<WaypointStore>();
    }
    return *options_.waypoints;
}

std::shared_ptr<const LoadedSchematic> Session::schematic() const {
    return options_.schematic;
}

SchematicPlacements &Session::schematicPlacements() {
    if (!options_.schematicPlacements) {
        options_.schematicPlacements = std::make_shared<SchematicPlacements>();
    }
    return *options_.schematicPlacements;
}

std::string Session::serverAddress() const {
    return options_.target.host + ":" + std::to_string(options_.target.port);
}

std::string Session::language() const {
    const auto chosen = options_.modules ? options_.modules->language() : std::string("auto");
    return i18n::normalize(chosen != "auto" ? chosen : clientLanguage_);
}

std::optional<std::string> Session::xboxAuthorization() {
    if (options_.authentication == nullptr) {
        return std::nullopt;
    }
    XboxLiveToken token;
    std::string error;
    if (!options_.authentication->getXboxLiveAuthentication().requestToken("http://xboxlive.com", token, error)) {
        logger_.warning(kLogCategory, "Xbox token unavailable: " + error);
        return std::nullopt;
    }
    return token.getAuthorizationHeader();
}

int Session::pingMs() const {
    const int toPlayer = static_cast<int>(player_.getNetworkStatus().mCurrentPing);
    const int toServer = server_ ? static_cast<int>(server_->getNetworkStatus().mCurrentPing) : 0;
    return std::max(0, toPlayer) + std::max(0, toServer);
}

ModuleHost *Session::moduleHost() {
    return moduleHost_.get();
}

const std::string &Session::address() const {
    return address_;
}

int Session::protocolVersion() const {
    return incoming_.mProtocolVersion;
}

const std::string &Session::gameVersion() const {
    return incoming_.mGameVersion;
}

void Session::setState(SessionState state) {
    state_.store(state);
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + ": " + std::string(toString(state)));
}

void Session::cancel() {
    cancelled_.store(true);
}

void Session::disconnect(const std::string &message) {
    {
        std::lock_guard<std::mutex> lock(pendingMutex_);
        pendingDisconnect_ = message;
    }
    cancelled_.store(true);
}

void Session::sendMessage(const std::string &message) {
    std::lock_guard<std::mutex> lock(pendingMutex_);
    pendingMessages_.push_back(message);
}

void Session::setPremiumLocks(bool enforced, const std::vector<std::string> &lockedModules) {
    std::lock_guard<std::mutex> lock(premiumMutex_);
    premiumEnforced_ = enforced;
    premiumLockedModules_ = lockedModules;
    ++premiumRevision_;
}

void Session::synchronizePremiumLocks() {
    if (!moduleHost_) return;
    bool enforced;
    std::vector<std::string> lockedModules;
    uint64_t revision;
    {
        std::lock_guard<std::mutex> lock(premiumMutex_);
        revision = premiumRevision_;
        if (revision == appliedPremiumRevision_) return;
        enforced = premiumEnforced_;
        lockedModules = premiumLockedModules_;
    }
    moduleHost_->setPremiumLocks(enforced, lockedModules);
    appliedPremiumRevision_ = revision;
}

void Session::runChatLine(const std::string &line) {
    std::lock_guard<std::mutex> lock(pendingMutex_);
    pendingChatLines_.push_back(line);
}

void Session::transferPlayer(const std::string &host, uint16_t port) {
    std::lock_guard<std::mutex> lock(pendingMutex_);
    pendingTransfer_ = std::make_pair(host, port);
}

void Session::run() {
    const auto started = std::chrono::steady_clock::now();
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " accepted: client=" + address() +
                  " protocol=" + std::to_string(incoming_.mProtocolVersion) +
                  " encryption=" + (player_.isEncryptionEnabled() ? "on" : "off") +
                  " compression=" + (player_.isCompressionEnabled() ? "on" : "off"));
    bool relayed = false;
    std::string cause;
    try {
        bool authorized = resolve();
        if (authorized && options_.delegate) {
            std::string rejection;
            authorized = options_.delegate->onBeforeRelay(*this, rejection);
            if (!authorized) {
                player_.disconnect(rejection.empty() ? tr(*this, "Connection refused") : rejection);
                logger_.info(kLogCategory, "Session rejected before upstream connection: " + rejection);
            }
        }
        if (authorized && connectTarget()) {
            relayed = true;
            if (options_.delegate) {
                options_.delegate->onRelaying(*this);
            }
            relayUntilClosed();
        }
    } catch (const std::exception &error) {
        player_.disconnect(tr(*this, "Proxy session failed"));
        logger_.error(kLogCategory, std::string("Session failed: ") + error.what());
        cause = error.what();
    }
    if (cause.empty()) {
        cause = closeCause_;
        if (cause.empty() && server_ && server_->isClosed()) cause = server_->getDisconnectReason();
        if (cause.empty() && player_.isClosed()) cause = player_.getDisconnectReason();
        if (cause.empty()) cause = kSessionEndedReason;
    }
    logger_.info(kLogCategory, "Session " + std::to_string(id_) + " closed: " + cause);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " duration-ms=" + std::to_string(elapsed) +
                  " relayed=" + (relayed ? "yes" : "no") + " world-initialized=" +
                  (world_.player().initialized ? "yes" : "no") + " spawned=" + (spawned_ ? "yes" : "no"));
    setState(SessionState::Closed);
    if (options_.delegate) {
        options_.delegate->onClosed(*this, relayed, cause);
    }
}

bool Session::resolve() {
    if (!resolver_) {
        return true;
    }
    setState(SessionState::Resolving);
    std::string rejection;
    if (!resolver_(*this, options_, rejection)) {
        player_.disconnect(rejection.empty() ? tr(*this, "Connection refused") : rejection);
        logger_.info(kLogCategory, "Session rejected: " + rejection);
        return false;
    }
    return true;
}

ClientConnectionSettings Session::buildTargetSettings() {
    auto settings = baseTargetSettings(options_.target);
    settings.mDeferSpawn = true;
    settings.mDeferGameData = true;
    auto packs = options_.resourcePacks;
    if (!options_.visualsPackUuid.empty() && options_.modules &&
        options_.modules->visualsDisabled(serverAddress())) {
        packs.erase(std::remove_if(packs.begin(), packs.end(),
                                   [this](const auto &pack) { return pack->uuid() == options_.visualsPackUuid; }),
                    packs.end());
        logger_.info(kLogCategory, "Solar Visuals is turned off for " + serverAddress());
    }
    if (options_.schematic && options_.schematic->pack) {
        packs.push_back(options_.schematic->pack);
    }
    packs_.inject(std::move(packs), options_.resourcePacksRequired);
    packs_.attach(settings.mResourcePacks);
    packs_.setPlayerFilter([this](MinecraftPacketIds id, const std::string &payload) {
        return handleChunkCache(id, payload);
    });
    return settings;
}

ClientConnectionSettings Session::baseTargetSettings(const Target &target, bool transfer) {
    ClientConnectionSettings settings;
    settings.mHost = target.host;
    settings.mPort = target.port;
    settings.mProtocolVersion = incoming_.mProtocolVersion;
    settings.mGameVersion = ProtocolInfo::MINECRAFT_VERSION_NETWORK;
    settings.mIdentity = incoming_.mIdentity;
    settings.mClientData = readClientData(incoming_.mClientJwt);
    if (logger_.enabled(LogLevel::Debug)) {
        logger_.debug("login-profile", "Session " + std::to_string(id_) + " incoming=" +
            clientDataDiagnostic(ConnectionRequest::readJwtPayload(incoming_.mClientJwt)));
    }
    clientLanguage_ = settings.mClientData.mLanguageCode;
    const bool netherNet = target.transport == Transport::NetherNet;
    if (netherNet ? !target.endpoint.empty() : !target.host.empty()) {
        settings.mClientData.mServerAddress =
            netherNet ? target.endpoint : target.host + ":" + std::to_string(target.port);
    }
    if (options_.transformClientData) {
        options_.transformClientData(settings.mClientData);
    }
    settings.mAuthentication = options_.authentication;
    settings.mTimeoutMs = options_.timeoutMs;
    settings.mCancel = &cancelled_;
    settings.mEnableClientCache = false;
    if (netherNet && !target.endpoint.empty()) {
        settings.mTransportLayer = TransportLayer::NetherNet;
        settings.mNetherNet.mNetworkId = target.endpoint;
        settings.mNetherNet.mDisableTrickleIce = true;
        settings.mNetherNet.mSignaling =
            !transfer && options_.outboundSignaling != nullptr
                ? options_.outboundSignaling
                : std::make_shared<EndpointSignaling>(target.endpoint, &cancelled_);
    }
    if (!transfer && options_.configureConnection) {
        options_.configureConnection(settings);
    }
    if (logger_.enabled(LogLevel::Debug)) {
        auto outgoing = settings.mClientData;
        ClientConnectionRequest::applyClientDefaults(outgoing, outgoing.mServerAddress,
            settings.mIdentity.mDisplayName, settings.mGameVersion);
        logger_.debug("login-profile", "Session " + std::to_string(id_) + " outgoing-preview=" +
            clientDataDiagnostic(ClientConnectionRequest::toJson(outgoing)));
    }
    if (settings.mTransportLayer == TransportLayer::RakNet && !settings.mHost.empty() &&
        (transfer || options_.outboundSignaling == nullptr)) {
        if (const auto endpoint = findNetherNetEndpoint(settings.mHost, settings.mPort, &cancelled_)) {
            settings.mTransportLayer = TransportLayer::NetherNet;
            settings.mNetherNet.mNetworkId = *endpoint;
            settings.mNetherNet.mDisableTrickleIce = true;
            settings.mNetherNet.mSignaling = std::make_shared<EndpointSignaling>(*endpoint, &cancelled_);
        }
    }
    if (logger_.enabled(LogLevel::Debug)) {
        settings.mDiagnostic = [logger = logger_, id = id_](const std::string &message) {
            logger.debug("network", "Session " + std::to_string(id) + ": " + message);
        };
        settings.mPacketObserver = [logger = logger_, id = id_](MinecraftPacketIds packet) {
            switch (packet) {
            case MinecraftPacketIds::NetworkSettings:
            case MinecraftPacketIds::PlayStatus:
            case MinecraftPacketIds::ServerToClientHandshake:
            case MinecraftPacketIds::ResourcePacksInfo:
            case MinecraftPacketIds::ResourcePackStack:
            case MinecraftPacketIds::StartGame:
                logger.debug("network", "Session " + std::to_string(id) + " login packet-id=" + std::to_string(static_cast<int>(packet)));
                break;
            default: break;
            }
        };
    }
    return settings;
}

bool Session::connectTarget() {
    setState(SessionState::ConnectingTarget);
    logger_.info(kLogCategory, "Session " + std::to_string(id_) + " connecting to target");
    const auto settings = buildTargetSettings();
    const auto started = std::chrono::steady_clock::now();
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " target=" +
        (settings.mTransportLayer == TransportLayer::NetherNet ? settings.mNetherNet.mNetworkId : settings.mHost + ":" + std::to_string(settings.mPort)) +
        " transport=" + (settings.mTransportLayer == TransportLayer::NetherNet ? "NetherNet" : "RakNet") +
        " protocol=" + std::to_string(settings.mProtocolVersion) + " game-version=" + settings.mGameVersion +
        " timeout-ms=" + std::to_string(settings.mTimeoutMs));
    auto result = ClientNetworkSystem::dial(settings);
    if (result.mConnection == nullptr) {
        player_.disconnect(trf(*this, "Target connection failed: {0}", {result.mError}));
        logger_.warning(kLogCategory, "Target connection failed: " + result.mError);
        return false;
    }
    server_ = std::move(result.mConnection);
    rememberUpstreamIdentity(result.mIdentity);
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " target connected in " +
        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()) +
        " ms; encryption=" + (server_->isEncryptionEnabled() ? "on" : "off") +
        " compression=" + (server_->isCompressionEnabled() ? "on" : "off") +
        " mtu=" + std::to_string(server_->getTransport()->getMtuSize()) + " packs-stage=" + std::to_string(static_cast<int>(packs_.stage())));
    server_->setCodecContext(&registry_.context());
    player_.setCodecContext(&registry_.context());
    if (!packs_.completed()) {
        throw std::runtime_error("Resource pack negotiation did not complete");
    }
    return true;
}

void Session::sendToPlayer(const Packet &packet) {
    player_.send(packet);
}

void Session::sendToServer(const Packet &packet) {
    if (server_ == nullptr) {
        return;
    }
    if (packet.getId() == MinecraftPacketIds::PlayerSkin) {
        auto update = static_cast<const PlayerSkinPacket &>(packet);
        forwardToServer(update);
        return;
    }
    if (!relogState_.translates(packet.getId())) {
        if (!holdUpstream(packet.getId(), encode(packet))) {
            server_->send(packet);
        }
        return;
    }
    if (auto copy = player_.decode(encode(packet))) {
        forwardToServer(*copy);
    }
}

void Session::forwardToServer(Packet &packet) {
    if (server_ == nullptr) {
        return;
    }
    if (packet.getId() == MinecraftPacketIds::PlayerSkin) {
        auto &update = static_cast<PlayerSkinPacket &>(packet);
        try {
            update.mSkin = classicSkinForUpdate(update.mSkin);
        } catch (const std::invalid_argument &error) {
            logger_.warning(kLogCategory, std::string("Ignoring invalid skin update: ") + error.what());
            return;
        }
        if (const auto &self = world_.selfListEntry()) {
            update.mUuid = self->mUuid;
        }
        update.mClientAuthored = true;
        update.mOldSkinName.clear();
    }
    if (relogState_.translates(packet.getId())) {
        relogState_.toServer(packet);
    }
    if (holdUpstream(packet.getId(), encode(packet))) {
        return;
    }
    server_->send(packet);
}

bool Session::holdUpstream(MinecraftPacketIds id, const std::string &payload) {
    if (!automation_.blinking && automation_.fakeLagDelayMs <= 0) {
        return false;
    }
    switch (id) {
    case MinecraftPacketIds::NetworkStackLatency:
        if (automation_.fakeLagDelayMs <= 0) return false;
        break;
    case MinecraftPacketIds::RequestChunkRadius:
    case MinecraftPacketIds::SubChunkRequest:
    case MinecraftPacketIds::ResourcePackClientResponse:
    case MinecraftPacketIds::ResourcePackChunkRequest:
    case MinecraftPacketIds::ServerboundLoadingScreen:
    case MinecraftPacketIds::SetLocalPlayerAsInitialized:
    case MinecraftPacketIds::PacketViolationWarning:
    case MinecraftPacketIds::Disconnect:
        return false;
    default:
        break;
    }
    if (heldUpstream_.empty()) upstreamHeldSince_ = std::chrono::steady_clock::now();
    heldUpstream_.push_back(payload);
    if (heldUpstream_.size() >= kMaximumHeldUpstream) {
        releaseUpstream();
    }
    return true;
}

void Session::releaseUpstream() {
    auto held = std::move(heldUpstream_);
    heldUpstream_.clear();
    if (server_ == nullptr) {
        return;
    }
    for (size_t index = 0; index < held.size(); ++index) {
        server_->sendRaw(held[index]);
        if ((index + 1) % kUpstreamReleaseBatch == 0) {
            server_->flush();
        }
    }
    if (!held.empty()) {
        server_->flush();
    }
}

std::string Session::encode(const Packet &packet) const {
    BinaryStream stream;
    packet.writeWithHeader(stream, registry_.context());
    return stream.getBuffer();
}

void Session::flushServer() {
    if (server_ != nullptr) {
        server_->flush();
    }
}

bool Session::ghostActive() {
    if (!moduleHost_) {
        return false;
    }
    auto *ghost = moduleHost_->find("ghost");
    return ghost != nullptr && moduleHost_->isEnabled(*ghost);
}

void Session::message(const std::string &text) {
    if (ghostActive()) {
        return;
    }
    TextPacket packet;
    packet.mType = TextPacket::Type::Raw;
    packet.mNeedsTranslation = false;
    packet.mMessage = chat::prefixed(text);
    player_.send(packet);
}

void Session::sendChat(const std::string &text) {
    TextPacket packet;
    packet.mType = TextPacket::Type::Chat;
    packet.mNeedsTranslation = false;
    packet.mSourceName = identity().mDisplayName;
    packet.mMessage = text;
    sendToServer(packet);
}

bool Session::showDduiClickUi() {
    return dduiClickUi_->open(*this);
}

void Session::showForm(const CustomForm &form, FormResponse onResponse) {
    ModalFormRequestPacket packet;
    packet.mFormId = forms_.open(std::move(onResponse));
    packet.mFormData = form.json();
    player_.send(packet);
}

void Session::showMenu(const MenuForm &form, MenuResponse onChoice) {
    ModalFormRequestPacket packet;
    packet.mFormId = forms_.open([onChoice = std::move(onChoice), buttons = form.size()](const json::Value *value) {
        if (value == nullptr || !value->isNumber() || value->mNumber < 0) {
            return;
        }
        const auto button = static_cast<size_t>(value->mNumber);
        if (button < buttons) {
            onChoice(button);
        }
    });
    packet.mFormData = form.json();
    player_.send(packet);
}

const Logger &Session::logger() const {
    return logger_;
}

bool Session::handleFormResponse(MinecraftPacketIds id, const std::string &payload) {
    if (id != MinecraftPacketIds::ModalFormResponse) {
        return false;
    }
    const auto response = std::dynamic_pointer_cast<ModalFormResponsePacket>(player_.decode(payload));
    if (response == nullptr) {
        return false;
    }
    if (autoReconnectFormId_ != 0 && response->mFormId == autoReconnectFormId_ && response->mHasCancelReason &&
        response->mCancelReason == ModalFormResponsePacket::CancelReason::UserBusy) {
        autoReconnectRetryAt_ = std::chrono::steady_clock::now() + kAutoReconnectRetry;
        return true;
    }
    try {
        return forms_.handleResponse(*response);
    } catch (const std::exception &error) {
        message(chat::failure(tr(*this, error.what())));
        return true;
    }
}

void Session::startModules() {
    if (!options_.modules) {
        return;
    }
    try {
        bool premiumEnforced;
        std::vector<std::string> lockedModules;
        {
            std::lock_guard<std::mutex> lock(premiumMutex_);
            premiumEnforced = premiumEnforced_;
            lockedModules = premiumLockedModules_;
            appliedPremiumRevision_ = premiumRevision_;
        }
        moduleHost_ = std::make_unique<ModuleHost>(*this, options_.modules, logger_, premiumEnforced, lockedModules);
        commands_ = std::make_unique<CommandDispatcher>(*this, *moduleHost_);
    } catch (const std::exception &error) {
        commands_.reset();
        moduleHost_.reset();
        logger_.error(kLogCategory, std::string("Modules are unavailable for this session: ") + error.what());
    }
}

void Session::stopModules() {
    dduiClickUi_->reset();
    commands_.reset();
    if (moduleHost_) {
        moduleHost_->shutdown();
        moduleHost_.reset();
        shapes_.clear(*this);
    }
}

bool Session::handleTransfer(MinecraftPacketIds id, const std::string &payload) {
    if (id != MinecraftPacketIds::Transfer) {
        return false;
    }
    if (transferring_ || relogDial_.valid()) {
        return true;
    }
    const auto transfer = std::dynamic_pointer_cast<TransferPacket>(server_->decode(payload));
    if (transfer == nullptr) {
        return false;
    }
    const auto port = static_cast<uint16_t>(transfer->mPort);
    logger_.info(kLogCategory, "Session " + std::to_string(id_) + " server transfer requested: " +
                 transfer->mAddress + ":" + std::to_string(port));
    if (options_.delegate && options_.delegate->onServerTransfer(*this, transfer->mAddress, port)) {
        return true;
    }
    try {
        pendingTransferFrom_ = serverAddress();
        upstreamTransfer_ = targetFromTransfer(*transfer);
        logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " transfer intercepted; keeping the client connection open");
    } catch (const std::exception &error) {
        disconnect(trf(*this, "Invalid server transfer: {0}", {error.what()}));
    }
    return true;
}

bool Session::handleChunkCache(MinecraftPacketIds id, const std::string &payload) {
    if (id == MinecraftPacketIds::ClientCacheStatus) {
        if (const auto status = std::dynamic_pointer_cast<ClientCacheStatusPacket>(player_.decode(payload))) {
            chunkCache_.setClientSupport(status->mSupported);
        }
        return true;
    }
    if (id == MinecraftPacketIds::ClientCacheBlobStatus) {
        if (const auto status = std::dynamic_pointer_cast<ClientCacheBlobStatusPacket>(player_.decode(payload))) {
            ClientCacheMissResponsePacket response;
            if (chunkCache_.answer(*status, response)) {
                player_.send(response);
            }
        }
        return true;
    }
    return false;
}

bool Session::handleChatCommand(MinecraftPacketIds id, const std::string &payload) {
    if (!commands_ || id != MinecraftPacketIds::Text) {
        return false;
    }
    const auto text = std::dynamic_pointer_cast<TextPacket>(player_.decode(payload));
    if (text == nullptr || text->mType != TextPacket::Type::Chat) {
        return false;
    }
    return commands_->handleChat(text->mMessage);
}

bool Session::processPacket(PacketDirection direction, MinecraftPacketIds id, const std::string &payload,
                            BedrockConnection &from, BedrockConnection &to) {
    const bool gameModeDiagnostic = isGameModeDiagnosticPacket(id);
    const bool worldObserves = World::observes(direction, id);
    const bool skinUpdate = direction == PacketDirection::ClientToServer && id == MinecraftPacketIds::PlayerSkin;
    const bool inventoryObserves = Inventory::observes(direction, id);
    const bool blocksObserve = BlockWorld::observes(direction, id);
    const bool teleporterObserves = Teleporter::observes(direction, id);
    const bool dispatched = moduleHost_ && moduleHost_->wants(direction, id);
    const bool dispatchedLate = moduleHost_ && moduleHost_->wantsLate(direction, id);
    const bool hudObserves = direction == PacketDirection::ServerToClient && id == MinecraftPacketIds::SetTitle;
    const bool cameraObserves =
        direction == PacketDirection::ServerToClient &&
        (id == MinecraftPacketIds::CameraPresets || id == MinecraftPacketIds::CameraInstruction);
    if (!worldObserves && !inventoryObserves && !blocksObserve && !teleporterObserves && !dispatched &&
        !dispatchedLate && !hudObserves && !cameraObserves && !skinUpdate &&
        !(gameModeDiagnostic && logger_.enabled(LogLevel::Debug))) {
        return false;
    }
    auto packet = from.decode(payload);
    if (packet == nullptr) {
        if (decodeFailures_.insert(static_cast<int>(id)).second) {
            logger_.warning(kLogCategory, std::string("Could not decode ") +
                                              (direction == PacketDirection::ServerToClient ? "server" : "client") +
                                              " packet " + std::to_string(static_cast<int>(id)) + ": " +
                                              from.getLastDecodeError());
        }
        return false;
    }
    if (gameModeDiagnostic && logger_.enabled(LogLevel::Debug)) {
        const auto directionName = direction == PacketDirection::ServerToClient ? "server->client" : "client->server";
        std::string details;
        if (const auto *start = dynamic_cast<const StartGamePacket *>(packet.get())) {
            const int playerMode = static_cast<int>(start->mPlayerGameType);
            const int levelMode = static_cast<int>(start->mLevelGameType);
            details = " player_mode=" + std::to_string(playerMode) + "(" + gameTypeName(playerMode) +
                      ") level_mode=" + std::to_string(levelMode) + "(" + gameTypeName(levelMode) +
                      ") runtime_id=" + std::to_string(start->mRuntimeActorId) +
                      " unique_id=" + std::to_string(start->mUniqueActorId);
        } else if (const auto *setMode = dynamic_cast<const SetPlayerGameTypePacket *>(packet.get())) {
            details = " mode=" + std::to_string(setMode->mGamemode) + "(" + gameTypeName(setMode->mGamemode) + ")";
        } else if (const auto *updateMode = dynamic_cast<const UpdatePlayerGameTypePacket *>(packet.get())) {
            const int mode = static_cast<int>(updateMode->mGameType);
            details = " mode=" + std::to_string(mode) + "(" + gameTypeName(mode) + ") actor_id=" +
                      std::to_string(updateMode->mActorId) + " tick=" + std::to_string(updateMode->mTick) +
                      " self_unique_id=" + std::to_string(world_.player().uniqueId) +
                      " targets_self=" + (updateMode->mActorId == world_.player().uniqueId ? "true" : "false");
        } else if (const auto *settings = dynamic_cast<const AdventureSettingsPacket *>(packet.get())) {
            details = " unique_id=" + std::to_string(settings->mUniqueActorId) +
                      " player_permission=" + std::to_string(static_cast<int>(settings->mPlayerPermission)) +
                      " command_permission=" + std::to_string(static_cast<int>(settings->mCommandPermission)) +
                      " flags=[";
            for (size_t index = 0; index < settings->mSettings.size(); ++index) {
                if (index != 0) details += ",";
                details += std::to_string(static_cast<int>(settings->mSettings[index]));
            }
            details += "]";
        } else if (const auto *abilities = dynamic_cast<const UpdateAbilitiesPacket *>(packet.get())) {
            details = " unique_id=" + std::to_string(abilities->mAbilities.mUniqueActorId) +
                      " player_permission=" + std::to_string(abilities->mAbilities.mPlayerPermission) +
                      " command_permission=" + std::to_string(abilities->mAbilities.mCommandPermission) +
                      " layers=[";
            for (size_t index = 0; index < abilities->mAbilities.mAbilityLayers.size(); ++index) {
                if (index != 0) details += ";";
                const auto &layer = abilities->mAbilities.mAbilityLayers[index];
                details += "type=" + std::to_string(layer.mLayerType) +
                           ",set=" + std::to_string(layer.mAbilitiesSet) +
                           ",values=" + std::to_string(layer.mAbilityValues) +
                           ",fly=" + std::to_string(layer.mFlySpeed) +
                           ",walk=" + std::to_string(layer.mWalkSpeed);
            }
            details += "]";
        }
        logger_.debug("gamemode", "Session " + std::to_string(id_) + " " + directionName + " " +
                      packet->getName() + details + " tracked_mode_before=" +
                      std::to_string(world_.player().gameMode));
    }
    bool rewritten = skinUpdate;
    if (direction == PacketDirection::ServerToClient && id == MinecraftPacketIds::StartGame) {
        xrayBlocks_ = injectXrayBlocks(static_cast<StartGamePacket &>(*packet));
        rewritten = xrayBlocks_;
    }
    if (direction == PacketDirection::ClientToServer && teleporter_.interceptClient(*packet, rewritten)) {
        return true;
    }
    if (direction == PacketDirection::ServerToClient) {
        if (worldObserves) {
            world_.observe(direction, *packet);
        }
        if (gameModeDiagnostic && logger_.enabled(LogLevel::Debug)) {
            logger_.debug("gamemode", "Session " + std::to_string(id_) + " server->client post-observe " +
                          packet->getName() + " tracked_mode=" + std::to_string(world_.player().gameMode) +
                          "(" + gameTypeName(world_.player().gameMode) + ")");
        }
        if (blocksObserve) {
            blocks_.observe(direction, *packet);
        }
        if (teleporterObserves) {
            teleporter_.observe(direction, *packet);
        }
        if (inventoryObserves) {
            const auto verdict = inventory_.observe(direction, *packet);
            if (verdict == InventoryVerdict::Consumed) {
                return true;
            }
            rewritten = rewritten || verdict == InventoryVerdict::Rewritten;
        }
    }
    if (cameraObserves && id == MinecraftPacketIds::CameraPresets) {
        automation_.camera.observe(static_cast<CameraPresetsPacket &>(*packet));
    } else if (cameraObserves && automation_.camera.observe(static_cast<CameraInstructionPacket &>(*packet))) {
        return true;
    }
    if (dispatched) {
        PacketEvent event(direction, packet, *this);
        moduleHost_->dispatch(event);
        if (event.cancelled()) {
            return true;
        }
        rewritten = rewritten || event.modified();
    }
    if (hudObserves && automation_.hud.onServerTitle(static_cast<SetTitlePacket &>(*packet))) {
        rewritten = true;
    }
    if (direction == PacketDirection::ClientToServer && id == MinecraftPacketIds::PlayerAuthInput &&
        !teleporter_.tweening() && interactor_.drive(static_cast<PlayerAuthInputPacket &>(*packet))) {
        rewritten = true;
    }
    if (direction == PacketDirection::ClientToServer) {
        if (worldObserves) {
            world_.observe(direction, *packet);
        }
        if (inventoryObserves) {
            inventory_.observe(direction, *packet);
        }
        if (blocksObserve) {
            blocks_.observe(direction, *packet);
        }
        if (teleporterObserves) {
            teleporter_.observe(direction, *packet);
        }
        if (dispatchedLate) {
            PacketEvent late(direction, packet, *this);
            moduleHost_->dispatchLate(late);
            rewritten = rewritten || late.modified();
        }
    }
    if (direction == PacketDirection::ServerToClient && id == MinecraftPacketIds::LevelChunk) {
        auto &chunk = static_cast<LevelChunkPacket &>(*packet);
        const int sections = blocks_.heightRange(chunk.mDimension).subChunkCount;
        if (chunkCache_.apply(chunk, blocks_.palette(), sections)) {
            rewritten = true;
        }
    }
    if (direction == PacketDirection::ServerToClient) {
        rewritten = teleporter_.rewriteServer(*packet) || rewritten;
    }
    if (rewritten) {
        if (direction == PacketDirection::ClientToServer) {
            forwardToServer(*packet);
        } else {
            to.send(*packet);
        }
        return true;
    }
    if (direction == PacketDirection::ClientToServer && relogState_.translates(id)) {
        forwardToServer(*packet);
        return true;
    }
    return false;
}

std::string Session::commandPrefix() const {
    return moduleHost_ ? options_.modules->commandPrefix() : std::string(".");
}

void Session::enableServerDisabler() {
    if (!moduleHost_ || !isLifeboatHost(options_.target.host)) {
        return;
    }
    auto *disabler = moduleHost_->find("disabler");
    auto *mode = disabler == nullptr ? nullptr : disabler->findSetting("mode");
    if (mode == nullptr || (moduleHost_->isEnabled(*disabler) && mode->valueText() == kLifeboatMode)) {
        return;
    }
    moduleHost_->setSetting(*disabler, *mode, kLifeboatMode);
    moduleHost_->setEnabled(*disabler, true);
    message(chat::code('6') + trf(*this, "Disabler has been set to {0} for this server.",
                                  {chat::code('6') + "lifeboat" + chat::gray()}));
}

void Session::handlePlayerSpawn(MinecraftPacketIds id) {
    if (spawned_ || id != MinecraftPacketIds::SetLocalPlayerAsInitialized) {
        return;
    }
    spawned_ = true;
    enableServerDisabler();
    if (!options_.joinMessages || ghostActive()) {
        return;
    }
    notify(*this, chat::code('l') + chat::accent() + "Solar Proxy",
           trf(*this, "Welcome to Solar Proxy! Use {0} to get started.", {commandPrefix() + "help"}));
    welcomeAt_ = std::chrono::steady_clock::now() + kWelcomeDelay;
}

void Session::deliverJoinMessages() {
    const auto now = std::chrono::steady_clock::now();
    if (welcomeAt_ && now >= *welcomeAt_) {
        welcomeAt_.reset();
        const auto changelog = Changelog::instance().cachedMessage(language());
        if (changelog) {
            message("\n" + *changelog + "\n");
        } else {
            changelogPending_ = true;
        }
        const auto accent = chat::accent();
        message("\n" + chat::code('l') + accent + trf(*this, "You are playing on {0}", {accent + "Solar Proxy"}) + "\n" +
                chat::reset() + accent +
                trf(*this, "Type {0} for a list of commands.", {commandPrefix() + "help"}) + "\n");
        return;
    }
    if (changelogPending_) {
        if (const auto changelog = Changelog::instance().cachedMessage(language())) {
            changelogPending_ = false;
            message("\n" + *changelog + "\n");
        }
    }
}

bool Session::handleClientPacket(std::string &payload) {
    MinecraftPacketIds id;
    if (!BedrockConnection::peekPacketId(payload, id)) {
        return false;
    }
    if (dduiClickUi_->handleIncoming(*this, player_, payload)) return true;
    if (identitySwap_ && id == MinecraftPacketIds::PlayerSkin) {
        if (auto packet = player_.decode(payload); packet != nullptr && swapPlayerIdentity(*packet, false)) {
            payload = encode(*packet);
        }
    }
    if (id == MinecraftPacketIds::ServerboundLoadingScreen) {
        const auto loading = std::dynamic_pointer_cast<ServerboundLoadingScreenPacket>(player_.decode(payload));
        if (loading != nullptr && relogState_.consumeLoadingScreen(*loading)) {
            return true;
        }
    }
    if (server_ == nullptr) {
        if (!handleChatCommand(id, payload) && !handleCommandRequest(id, payload)) {
            handleFormResponse(id, payload);
        }
        return true;
    }
    handlePlayerSpawn(id);
    if (handleChunkCache(id, payload) || handleChatCommand(id, payload) || handleCommandRequest(id, payload) ||
        handleFormResponse(id, payload)) {
        return true;
    }
    if (processPacket(PacketDirection::ClientToServer, id, payload, player_, *server_)) {
        return true;
    }
    if (server_ != nullptr && relogState_.translates(id)) {
        if (auto packet = player_.decode(payload)) {
            forwardToServer(*packet);
            return true;
        }
    }
    return false;
}

bool Session::handleCommandRequest(MinecraftPacketIds id, const std::string &payload) {
    if (!commands_ || id != MinecraftPacketIds::CommandRequest) {
        return false;
    }
    const auto request = std::dynamic_pointer_cast<CommandRequestPacket>(player_.decode(payload));
    return request != nullptr && commands_->handleCommandRequest(request->mCommand);
}

bool Session::handleAvailableCommands(MinecraftPacketIds id, const std::string &payload) {
    if (!commands_ || id != MinecraftPacketIds::AvailableCommands) {
        return false;
    }
    const auto commands = std::dynamic_pointer_cast<AvailableCommandsPacket>(server_->decode(payload));
    if (commands == nullptr) {
        return false;
    }
    serverCommands_ = commands;
    refreshCommands();
    return true;
}

void Session::refreshCommands() {
    const auto stored = std::dynamic_pointer_cast<AvailableCommandsPacket>(serverCommands_);
    if (!commands_ || stored == nullptr) {
        return;
    }
    AvailableCommandsPacket merged = *stored;
    if (!ghostActive()) {
        commands_->appendAvailable(merged);
    }
    player_.send(merged);
}

void Session::rememberUpstreamIdentity(const ClientIdentityData &upstream) {
    clientUuid_ = incoming_.mIdentity.mIdentity;
    clientXuid_ = incoming_.mIdentity.mXuid;
    upstreamUuid_ = upstream.mIdentity;
    upstreamXuid_ = upstream.mXuid;
    identitySwap_ = !clientUuid_.empty() && !upstreamUuid_.empty() && clientUuid_ != upstreamUuid_;
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " identity client=" + incoming_.mIdentity.mDisplayName +
        " upstream=" + upstream.mDisplayName + " swap=" + (identitySwap_ ? "yes" : "no"));
}

bool Session::swapPlayerIdentity(Packet &packet, bool toClient) const {
    const auto from = Uuid::fromString(toClient ? upstreamUuid_ : clientUuid_);
    const auto to = Uuid::fromString(toClient ? clientUuid_ : upstreamUuid_);
    const std::string &fromXuid = toClient ? upstreamXuid_ : clientXuid_;
    const std::string &toXuid = toClient ? clientXuid_ : upstreamXuid_;
    bool changed = false;
    if (auto *list = dynamic_cast<PlayerListPacket *>(&packet)) {
        for (auto &entry : list->mEntries) {
            if (entry.mUuid == from) {
                entry.mUuid = to;
                if (!fromXuid.empty() && entry.mXuid == fromXuid) {
                    entry.mXuid = toXuid;
                }
                changed = true;
            }
        }
    } else if (auto *player = dynamic_cast<AddPlayerPacket *>(&packet)) {
        if (player->mUuid == from) {
            player->mUuid = to;
            changed = true;
        }
    } else if (auto *skin = dynamic_cast<PlayerSkinPacket *>(&packet)) {
        if (skin->mUuid == from) {
            skin->mUuid = to;
            changed = true;
        }
    }
    return changed;
}

bool Session::handleServerPacket(std::string &payload) {
    if (upstreamTransfer_ && !transferring_) return true;
    MinecraftPacketIds id;
    if (!BedrockConnection::peekPacketId(payload, id)) {
        return false;
    }
    if (logger_.enabled(LogLevel::Debug) && (id == MinecraftPacketIds::StartGame ||
        id == MinecraftPacketIds::PlayStatus || id == MinecraftPacketIds::ChangeDimension ||
        id == MinecraftPacketIds::Transfer || id == MinecraftPacketIds::ContainerOpen ||
        id == MinecraftPacketIds::ContainerClose || id == MinecraftPacketIds::ItemStackResponse)) {
        if (const auto packet = server_->decode(payload)) {
            std::string details;
            if (const auto *status = dynamic_cast<const PlayStatusPacket *>(packet.get())) {
                details = " status=" + std::to_string(static_cast<int>(status->mStatus));
            }
            logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " server -> client: " +
                packet->getName() + " bytes=" + std::to_string(payload.size()) + details);
        }
    }
    if (identitySwap_ && (id == MinecraftPacketIds::PlayerList || id == MinecraftPacketIds::AddPlayer ||
                          id == MinecraftPacketIds::PlayerSkin)) {
        if (auto packet = server_->decode(payload); packet != nullptr && swapPlayerIdentity(*packet, true)) {
            payload = encode(*packet);
        }
    }
    if (dropRelogDimensionData_ && id == MinecraftPacketIds::DimensionData) {
        dropRelogDimensionData_ = false;
        return true;
    }
    if (relogState_.translates(id)) {
        if (auto packet = server_->decode(payload)) {
            relogState_.toClient(*packet);
            payload = encode(*packet);
        }
    }
    if (RelogState::observes(id)) {
        if (const auto packet = server_->decode(payload)) {
            relogState_.observe(*packet, world_.player().runtimeId, world_.player().uniqueId);
        }
    }
    if (id == MinecraftPacketIds::ChunkRadiusUpdated) {
        if (const auto radius = std::dynamic_pointer_cast<ChunkRadiusUpdatedPacket>(server_->decode(payload))) {
            chunkRadius_ = radius->mRadius;
        }
    }
    if (handleTransfer(id, payload) || handleAvailableCommands(id, payload)) {
        return true;
    }
    if (id == MinecraftPacketIds::ItemRegistry) {
        if (const auto registry = std::dynamic_pointer_cast<ItemRegistryPacket>(server_->decode(payload))) {
            const bool injected = xrayBlocks_ && injectXrayItems(*registry);
            registry_.loadItems(*registry);
            if (injected) {
                player_.send(*registry);
                return true;
            }
        }
    }
    if (id == MinecraftPacketIds::AvailableActorIdentifiers) {
        if (const auto identifiers =
                std::dynamic_pointer_cast<AvailableActorIdentifiersPacket>(server_->decode(payload))) {
            if (addCustomActorIdentifiers(identifiers->mIdentifiers)) {
                payload = encode(*identifiers);
            }
        }
    }
    const bool handled = processPacket(PacketDirection::ServerToClient, id, payload, *server_, player_);
    if (id == MinecraftPacketIds::StartGame) {
        registry_.loadBlocks(blocks_.palette());
        shapes_.forget();
    }
    if (id == MinecraftPacketIds::StartGame || id == MinecraftPacketIds::ChangeDimension) {
        interactor_.reset();
    }
    return handled;
}

void Session::deliverPendingMessages() {
    std::vector<std::string> messages;
    std::vector<std::string> chatLines;
    std::optional<std::pair<std::string, uint16_t>> transfer;
    {
        std::lock_guard<std::mutex> lock(pendingMutex_);
        messages.swap(pendingMessages_);
        chatLines.swap(pendingChatLines_);
        transfer.swap(pendingTransfer_);
    }
    for (const auto &pending : messages) {
        message(pending);
    }
    for (const auto &line : chatLines) {
        if (commands_ && commands_->handleChat(line)) {
            continue;
        }
        if (server_ == nullptr) {
            continue;
        }
        if (!line.empty() && line.front() == '/') {
            if (commands_ && commands_->handleCommandRequest(line)) {
                continue;
            }
            CommandRequestPacket request;
            request.mCommand = line;
            request.mOrigin.mOrigin = CommandOriginType::Player;
            request.mOrigin.mUuid = Uuid::fromString(randomUuid());
            request.mInternal = false;
            sendToServer(request);
        } else {
            sendChat(line);
        }
    }
    if (transfer) {
        TransferPacket packet;
        packet.mAddress = transfer->first;
        packet.mPort = transfer->second;
        player_.send(packet);
    }
}

void Session::relayUntilClosed() {
    setState(SessionState::Relaying);
    logger_.info(kLogCategory, "Session " + std::to_string(id_) + " relaying game traffic");
    startModules();
    synchronizePremiumLocks();
    const PacketFilter clientFilter = [this](std::string &payload) {
        if (handleClientPacket(payload)) {
            return true;
        }
        MinecraftPacketIds id;
        return BedrockConnection::peekPacketId(payload, id) && holdUpstream(id, payload);
    };
    const PacketFilter serverFilter = [this](std::string &payload) {
        return handleServerPacket(payload);
    };
    auto nextTick = std::chrono::steady_clock::now() + kModuleTickInterval;
    auto nextDraw = std::chrono::steady_clock::now() + kDrawInterval;
    auto nextClick = std::chrono::steady_clock::now() + kClickTickInterval;
    auto nextDiagnostics = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    size_t clientPackets = 0;
    size_t serverPackets = 0;
    while (!cancelled_.load() && !player_.isClosed() && (server_ == nullptr || !server_->isClosed() ||
           upstreamTransfer_ || relogRequested_ || relogPhase_ != RelogPhase::Idle || holdKickedServer())) {
        player_.update();
        if (server_ != nullptr) {
            server_->update();
        }
        deliverPendingMessages();
        deliverJoinMessages();
        relogTick();
        if (!automation_.blinking && !heldUpstream_.empty() &&
            (automation_.fakeLagDelayMs <= 0 || std::chrono::steady_clock::now() - upstreamHeldSince_ >=
                std::chrono::milliseconds(automation_.fakeLagDelayMs))) {
            releaseUpstream();
        }
        size_t toServer = 0;
        size_t toPlayer = 0;
        if (server_ != nullptr) {
            toServer = relayPackets(player_, *server_, {}, clientFilter);
        } else {
            std::string payload;
            while (player_.receiveRaw(payload)) {
                ++toServer;
                handleClientPacket(payload);
            }
        }
        if (server_ != nullptr) {
            toPlayer = relayPackets(*server_, player_, {}, serverFilter);
        }
        clientPackets += toServer;
        serverPackets += toPlayer;
        if (logger_.enabled(LogLevel::Debug) && std::chrono::steady_clock::now() >= nextDiagnostics) {
            logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " traffic: client-packets=" +
                std::to_string(clientPackets) + " server-packets=" + std::to_string(serverPackets) +
                " client-ping-ms=" + std::to_string(player_.getNetworkStatus().mCurrentPing) +
                " server-ping-ms=" + std::to_string(server_ ? server_->getNetworkStatus().mCurrentPing : 0));
            nextDiagnostics = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        }
        teleporter_.update();
        if (moduleHost_ && std::chrono::steady_clock::now() >= nextTick) {
            nextTick += kModuleTickInterval;
            synchronizePremiumLocks();
            moduleHost_->tick();
            automation_.hud.setGhost(moduleEnabled(*this, "ghost"));
            if (auto update = automation_.hud.tick()) {
                if (update->clearTitle) {
                    sendTitle(kTitleClear, {}, 0);
                }
                if (update->showTitle) {
                    sendTitle(kTitleTimes, {}, HudChannel::kTitleStayTicks);
                }
                sendTitle(static_cast<int>(SetTitlePacket::Type::Subtitle), update->subtitle, 0);
                if (update->showTitle) {
                    sendTitle(kTitleTitle, HudChannel::title(), HudChannel::kTitleStayTicks);
                }
            }
        }
        if (moduleHost_ && std::chrono::steady_clock::now() >= nextClick) {
            nextClick = std::chrono::steady_clock::now() + kClickTickInterval;
            moduleHost_->clickTick();
        }
        if (moduleHost_ && world_.player().initialized && std::chrono::steady_clock::now() >= nextDraw) {
            nextDraw = std::chrono::steady_clock::now() + kDrawInterval;
            ShapeCanvas canvas(world_.player().dimensionId);
            moduleHost_->draw(canvas);
            shapes_.apply(*this, canvas.shapes());
        }
        player_.flush();
        if (server_ != nullptr) {
            server_->flush();
        }
        if (toServer == 0 && toPlayer == 0) {
            std::this_thread::sleep_for(kRelayIdleWait);
        }
    }
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " relay ended: client-packets=" +
        std::to_string(clientPackets) + " server-packets=" + std::to_string(serverPackets));
    teleporter_.cancelTween();
    stopModules();
    player_.flush();
    if (server_ != nullptr) {
        server_->flush();
    }
    disconnectBoth();
}

void Session::disconnectBoth() {
    setState(SessionState::Closing);
    std::optional<std::string> requested;
    {
        std::lock_guard<std::mutex> lock(pendingMutex_);
        requested = pendingDisconnect_;
    }
    const bool cancelled = cancelled_.load();
    const bool playerClosed = player_.isClosed();
    const bool serverClosed = server_ && server_->isClosed();
    closeCause_ = requested ? *requested : cancelled ? kShutdownReason :
        serverClosed ? server_->getDisconnectReason() : playerClosed ? player_.getDisconnectReason() : kSessionEndedReason;
    if (closeCause_.empty()) closeCause_ = "Connection closed without a reason";
    logger_.debug(kLogCategory, "Session " + std::to_string(id_) + " closing: origin=" +
        (requested ? "proxy-request" : cancelled ? "proxy-shutdown" : serverClosed ? "server" : playerClosed ? "client" : "relay") +
        " client-reason=" + player_.getDisconnectReason() + " server-reason=" +
        (server_ ? server_->getDisconnectReason() : "no target connection"));
    if (!player_.isClosed()) {
        if (requested) {
            player_.disconnect(*requested);
        } else {
            player_.disconnect(closeCause_);
        }
    }
    if (server_ != nullptr && !server_->isClosed()) {
        server_->disconnect(cancelled ? kShutdownReason : player_.getDisconnectReason());
    }
    if (relogServer_ != nullptr) {
        relogServer_->close(kShutdownReason);
    }
}

bool Session::relog() {
    if (relogRequested_ || relogDial_.valid() || relogPhase_ != RelogPhase::Idle || (server_ == nullptr && !kicked_)) {
        return false;
    }
    relogRequested_ = true;
    return true;
}

void Session::startRelog() {
    relogRequested_ = false;
    if (relogPhase_ != RelogPhase::Idle || (server_ == nullptr && !kicked_)) {
        return;
    }
    writeRelogCover();
    if (server_ != nullptr && !transferring_) {
        auto old = std::move(server_);
        old->setCodecContext(nullptr);
        old->close(kRelogReason);
    }
    relogDeadline_ = std::chrono::steady_clock::now() + kRelogTimeout;
    const bool countdown = !kicked_ && !transferring_;
    relogStepAt_ = std::chrono::steady_clock::now() + (countdown ? kRelogDelay : std::chrono::seconds(0));
    relogPhase_ = RelogPhase::Countdown;
    relogSecondsLeft_ = countdown ? static_cast<int>(kRelogDelay.count()) : 0;
    if (!transferring_) {
        sendTitle(kTitleTimes, {}, kCountdownStay);
        sendTitle(kTitleTitle, chat::code('6') + trf(*this, "Relogging in {0}s", {std::to_string(relogSecondsLeft_)}),
                  kCountdownStay);
    }
    if (countdown) {
        scheduleRelogShots(true);
    }
    player_.flush();
}

void Session::relogTick() {
    autoReconnectTick();
    relogShotsTick();
    if (relogPhase_ == RelogPhase::Idle && relogDial_.valid() &&
        relogDial_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto stale = relogDial_.get();
            if (stale.mConnection != nullptr) {
                stale.mConnection->close(kRelogReason);
            }
        } catch (const std::exception &error) {
            logger_.debug(kLogCategory, std::string("Abandoned reconnect failed: ") + error.what());
        }
    }
    if (upstreamTransfer_ && relogPhase_ == RelogPhase::Idle) {
        if (pendingTransferFrom_.empty()) pendingTransferFrom_ = serverAddress();
        transferring_ = true;
        relogRequested_ = true;
    }
    if (relogRequested_) {
        startRelog();
    }
    if (relogPhase_ == RelogPhase::Idle) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now >= relogDeadline_) {
        failRelog("timed out");
        return;
    }
    switch (relogPhase_) {
    case RelogPhase::Countdown:
        relogCountdownTick();
        if (now >= relogStepAt_) {
            if (!transferring_) {
                sendTitle(kTitleTimes, {}, kCoverStay);
                sendTitle(kTitleTitle, chat::code('6') + tr(*this, "Relogging..."), kCoverStay);
                player_.flush();
            }
            try {
                startRelogDial();
            } catch (const std::exception &error) {
                failRelog(error.what());
            }
        }
        break;
    case RelogPhase::Dialing:
        if (relogDial_.valid() && relogDial_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            ClientConnectionResult result;
            try {
                result = relogDial_.get();
            } catch (const std::exception &error) {
                failRelog(error.what());
                return;
            }
            if (result.mConnection == nullptr) {
                failRelog("reconnect: " + result.mError);
                return;
            }
            attachRelogServer(std::move(result));
        }
        break;
    case RelogPhase::ResetScreen:
        if (relogState_.loadingScreenEnded() || now >= relogStepAt_) {
            enterFinalScreen();
        }
        break;
    case RelogPhase::FinalScreen:
        if (relogState_.loadingScreenEnded() || now >= relogStepAt_) {
            restoreRelogCover();
            relogState_.finishLoadingScreens();
            relogPhase_ = RelogPhase::Idle;
            if (!transferring_) scheduleRelogShots(false);
            if (transferring_) {
                logger_.info(kLogCategory, "Session " + std::to_string(id_) + " server transfer completed through Solar: " +
                    options_.target.host + ":" + std::to_string(options_.target.port));
                if (options_.delegate) {
                    options_.delegate->onServerTransferCompleted(*this, pendingTransferFrom_, serverAddress());
                }
                pendingTransferFrom_.clear();
                transferring_ = false;
            } else if (options_.delegate) {
                options_.delegate->onReconnectCompleted(*this);
            }
        }
        break;
    case RelogPhase::Settling:
        if (now >= relogStepAt_) {
            restoreRelogCover();
            relogPhase_ = RelogPhase::Idle;
            if (!transferring_) scheduleRelogShots(false);
            if (transferring_) {
                logger_.info(kLogCategory, "Session " + std::to_string(id_) + " server transfer completed through Solar: " +
                    options_.target.host + ":" + std::to_string(options_.target.port));
                if (options_.delegate) {
                    options_.delegate->onServerTransferCompleted(*this, pendingTransferFrom_, serverAddress());
                }
                pendingTransferFrom_.clear();
                transferring_ = false;
            } else if (options_.delegate) {
                options_.delegate->onReconnectCompleted(*this);
            }
        }
        break;
    case RelogPhase::Idle:
        break;
    }
}

void Session::startRelogDial() {
    auto settings = upstreamTransfer_ ? baseTargetSettings(*upstreamTransfer_, true) :
                                       baseTargetSettings(options_.target);
    settings.mDeferSpawn = false;
    settings.mDeferGameData = false;
    settings.mChunkRadius = chunkRadius_ >= 1 ? chunkRadius_ : kDefaultChunkRadius;
    settings.mResourcePacks = {};
    settings.mResourcePacks.mRelayTimeoutMs = settings.mTimeoutMs;
    auto packsMatch = packs_.attachRelog(settings.mResourcePacks);
    relogDial_ = std::async(std::launch::async, [settings = std::move(settings), packsMatch = std::move(packsMatch)]() {
        auto result = ClientNetworkSystem::dial(settings);
        if (result.mConnection && result.mConnection->getItemRegistry() && !packsMatch()) {
            result.mConnection->close(kRelogReason);
            result.mConnection.reset();
            result.mError = "destination resource pack stack differs from the active stack";
        }
        return result;
    });
    relogPhase_ = RelogPhase::Dialing;
}

void Session::attachRelogServer(ClientConnectionResult result) {
    rememberUpstreamIdentity(result.mIdentity);
    relogServer_ = std::move(result.mConnection);
    relogStartGame_ = relogServer_->getStartGame();
    if (relogStartGame_ == nullptr) {
        failRelog("spawn: no start game");
        return;
    }
    if (!relogServer_->getItemRegistry()) {
        try {
            auto redirect = readRelogRedirect(*relogServer_);
            if (redirect) {
                if (!transferring_) {
                    pendingTransferFrom_ = serverAddress();
                    transferring_ = true;
                }
                relogServer_->close(kRelogReason);
                relogServer_.reset();
                relogStartGame_.reset();
                upstreamTransfer_ = std::move(redirect);
                relogStepAt_ = std::chrono::steady_clock::now();
                relogPhase_ = RelogPhase::Countdown;
                return;
            }
        } catch (const std::invalid_argument &error) {
            failRelog(error.what());
            return;
        }
        failRelog("spawn: no item registry");
        return;
    }
    const auto &position = relogStartGame_->mPlayerPosition;
    const auto validBlockCoordinate = [](double coordinate) {
        return coordinate >= std::numeric_limits<int>::min() && coordinate <= std::numeric_limits<int>::max();
    };
    if (!validBlockCoordinate(position.x) || !validBlockCoordinate(position.y) || !validBlockCoordinate(position.z)) {
        failRelog("spawn: invalid coordinates");
        return;
    }
    if (upstreamTransfer_) {
        if (server_ != nullptr) {
            server_->setCodecContext(nullptr);
            server_->close(kRelogReason);
            server_.reset();
        }
        options_.target = std::move(*upstreamTransfer_);
        upstreamTransfer_.reset();
        options_.configureConnection = {};
        options_.outboundSignaling.reset();
    }
    if (auto registry = relogServer_->getItemRegistry()) {
        auto items = *registry;
        if (xrayBlocks_) {
            injectXrayItems(items);
        }
        registry_.loadItems(items);
    }
    relogServer_->setCodecContext(&registry_.context());

    const auto &view = world_.player();
    const uint64_t viewRuntime = view.runtimeId;
    relogState_.setIdentitySwap(viewRuntime, relogStartGame_->mRuntimeActorId, view.uniqueId,
                                relogStartGame_->mUniqueActorId);
    relogState_.rebaseTicks();

    for (const auto &packet : relogState_.clearPackets(viewRuntime, view.uniqueId)) {
        deliverRelogPacket(*packet);
    }

    if (relogStartGame_->mDimensionId == view.dimensionId && !transferring_) {
        enterSeamlessWorld();
        return;
    }

    const uint32_t resetId = relogState_.reserveLoadingScreens(2);
    relogFinalScreen_ = resetId + 1;
    const int32_t resetDimension = relogResetDimension(view.dimensionId, relogStartGame_->mDimensionId);
    relogState_.expectLoadingScreenEnd(resetId);
    for (const auto &packet : relogDimensionPackets(viewRuntime, resetDimension, relogStartGame_->mPlayerPosition,
                                                    resetId)) {
        deliverRelogPacket(*packet);
    }
    const int chunkX = relogChunkCoordinate(position.x);
    const int chunkZ = relogChunkCoordinate(position.z);
    const int sections = blocks_.heightRange(resetDimension).subChunkCount;
    for (int x = chunkX - kRelogChunkRadius; x <= chunkX + kRelogChunkRadius; ++x) {
        for (int z = chunkZ - kRelogChunkRadius; z <= chunkZ + kRelogChunkRadius; ++z) {
            if (const auto chunk = emptyRelogChunk(resetDimension, x, z, sections)) {
                player_.send(*chunk);
            }
        }
    }
    player_.flush();
    relogStepAt_ = std::chrono::steady_clock::now() + kRelogLoadingGrace;
    relogPhase_ = RelogPhase::ResetScreen;
}

void Session::enterFinalScreen() {
    const uint64_t viewRuntime = world_.player().runtimeId;
    relogState_.expectLoadingScreenEnd(relogFinalScreen_);
    auto stage = relogDimensionPackets(viewRuntime, relogStartGame_->mDimensionId, relogStartGame_->mPlayerPosition,
                                       relogFinalScreen_);
    const int radius = std::max(relogServer_->getChunkRadius(), 1);
    for (auto &packet : relogStartPackets(viewRuntime, *relogStartGame_, radius)) {
        stage.push_back(std::move(packet));
    }
    for (const auto &packet : stage) {
        deliverRelogPacket(*packet);
    }
    player_.flush();
    server_ = std::move(relogServer_);
    heldUpstream_.clear();
    kicked_ = false;
    relogStartGame_.reset();
    dropRelogDimensionData_ = true;
    relogStepAt_ = std::chrono::steady_clock::now() + kRelogLoadingGrace;
    relogPhase_ = RelogPhase::FinalScreen;
}

void Session::enterSeamlessWorld() {
    const uint64_t viewRuntime = world_.player().runtimeId;
    const int32_t dimension = relogStartGame_->mDimensionId;
    std::vector<std::pair<int, int>> columns;
    blocks_.forEachColumn([&](int chunkX, int chunkZ, uint64_t) { columns.emplace_back(chunkX, chunkZ); });
    const int sections = blocks_.heightRange(dimension).subChunkCount;
    for (const auto &[x, z] : columns) {
        if (const auto chunk = emptyRelogChunk(dimension, x, z, sections)) {
            deliverRelogPacket(*chunk);
        }
    }
    const int radius = std::max(relogServer_->getChunkRadius(), 1);
    for (const auto &packet : relogStartPackets(viewRuntime, *relogStartGame_, radius)) {
        deliverRelogPacket(*packet);
    }
    player_.flush();
    server_ = std::move(relogServer_);
    heldUpstream_.clear();
    kicked_ = false;
    relogStartGame_.reset();
    dropRelogDimensionData_ = true;
    relogStepAt_ = std::chrono::steady_clock::now() + kRelogSettle;
    relogPhase_ = RelogPhase::Settling;
}

void Session::failRelog(const std::string &error) {
    const bool transfer = transferring_;
    const bool canStay = upstreamTransfer_ && server_ != nullptr && !server_->isClosed();
    upstreamTransfer_.reset();
    pendingTransferFrom_.clear();
    const auto reason = trf(*this, transfer ? "Server transfer failed: {0}" : "Relog failed: {0}", {error});
    logger_.warning(kLogCategory, reason);
    transferring_ = false;
    relogPhase_ = RelogPhase::Idle;
    relogState_.finishLoadingScreens();
    relogShots_.clear();
    automation_.camera.release(*this, CameraOwner::Relog);
    if (relogServer_ != nullptr) {
        relogServer_->close(kRelogReason);
        relogServer_.reset();
    }
    relogStartGame_.reset();
    restoreRelogCover();
    if (canStay) {
        message(reason);
        return;
    }
    if (server_ == nullptr && holdAfterKick(trf(*this, "Reconnect failed: {0}", {error}))) {
        return;
    }
    disconnect(reason);
}

bool Session::addCustomActorIdentifiers(Tag &root) {
    Tag *list = root.get("idlist");
    if (list == nullptr || !list->isList()) {
        return false;
    }
    std::set<std::string> known;
    int32_t highest = 0;
    for (const auto &entry : list->getList()) {
        if (!entry.isCompound()) {
            continue;
        }
        const auto identifier = entry.getString("id");
        if (!identifier.empty()) {
            known.insert(identifier);
        }
        const Tag *runtimeId = entry.get("rid");
        if (runtimeId != nullptr && runtimeId->getType() == Tag::Type::Int && runtimeId->asInt() > highest) {
            highest = runtimeId->asInt();
        }
    }
    bool added = false;
    std::vector<std::string> identifiers{"solar:beam", "solar:schematic_section", "solar:xray_box", "solar:player_esp",
                                         "solar:item_physics", "solar:bed_plate", "solar:explosion_radius",
                                         "solar:jump_circle", "solar:esp_2d",
                                         "solar:trajectory_marker", "solar:trajectory_segment",
                                         "solar:highlight_cube", "solar:target_circle"};
    for (const auto &identifier : killEffectEntities()) identifiers.push_back(identifier);
    for (const auto &identifier : identifiers) {
        if (known.count(identifier) != 0) {
            continue;
        }
        Tag entry = Tag::ofCompound();
        entry.putString("id", identifier);
        entry.putString("bid", "");
        entry.putInt("rid", ++highest);
        entry.putByte("hasspawnegg", 0);
        entry.putByte("summonable", 0);
        entry.putByte("experimental", 0);
        list->addToList(std::move(entry));
        added = true;
    }
    return added;
}

bool Session::autoReconnectEnabled() {
    if (!moduleHost_) {
        return false;
    }
    auto *module = moduleHost_->find("auto_reconnect");
    return module != nullptr && moduleHost_->isEnabled(*module);
}

bool Session::holdKickedServer() {
    if (relogRequested_ || relogPhase_ != RelogPhase::Idle || player_.isClosed()) {
        return false;
    }
    const auto reason = server_->getDisconnectReason();
    if (!holdAfterKick(reason)) {
        return false;
    }
    server_->setCodecContext(nullptr);
    server_->close(kRelogReason);
    server_.reset();
    logger_.info(kLogCategory, "Server kick held for auto reconnect: " + reason);
    return true;
}

bool Session::holdAfterKick(const std::string &reason) {
    if (player_.isClosed() || !autoReconnectEnabled()) {
        return false;
    }
    kicked_ = true;
    showAutoReconnectForm(reason);
    return true;
}

void Session::showAutoReconnectForm(std::string reason) {
    const auto first = reason.find_first_not_of(" \t\r\n");
    reason = first == std::string::npos ? "" : reason.substr(first, reason.find_last_not_of(" \t\r\n") - first + 1);
    if (reason.empty()) {
        reason = tr(*this, "No reason given");
    }
    MenuForm form(chat::code('6') + tr(*this, "Disconnected"));
    form.body(chat::gray() + tr(*this, "You were disconnected from the server.") + "\n\n" + chat::code('f') +
              trf(*this, "Reason: {0}", {chat::red() + reason}) + "\n\n" + chat::gray() +
              tr(*this, "Reconnecting automatically in 5 seconds."));
    form.button(chat::green() + tr(*this, "Reconnect"));
    const uint64_t generation = ++autoReconnectGeneration_;
    ModalFormRequestPacket packet;
    packet.mFormId = forms_.open([this, generation, reason](const json::Value *value) {
        if (autoReconnectGeneration_ != generation) {
            return;
        }
        if (value == nullptr || !value->isNumber() || value->mNumber != 0) {
            showAutoReconnectForm(reason);
            return;
        }
        autoReconnect();
    });
    packet.mFormData = form.json();
    autoReconnectFormId_ = packet.mFormId;
    autoReconnectFormData_ = packet.mFormData;
    autoReconnectAt_ = std::chrono::steady_clock::now() + kAutoReconnectDelay;
    autoReconnectRetryAt_.reset();
    player_.send(packet);
}

void Session::autoReconnect() {
    ++autoReconnectGeneration_;
    autoReconnectFormId_ = 0;
    autoReconnectAt_.reset();
    autoReconnectRetryAt_.reset();
    if (!relog()) {
        showAutoReconnectForm(tr(*this, "Reconnect failed: a relog is already running or the client is not connected"));
    }
}

void Session::autoReconnectTick() {
    const auto now = std::chrono::steady_clock::now();
    if (autoReconnectRetryAt_ && now >= *autoReconnectRetryAt_) {
        autoReconnectRetryAt_.reset();
        if (autoReconnectFormId_ != 0) {
            ModalFormRequestPacket packet;
            packet.mFormId = autoReconnectFormId_;
            packet.mFormData = autoReconnectFormData_;
            player_.send(packet);
        }
    }
    if (autoReconnectAt_ && now >= *autoReconnectAt_) {
        player_.send(ClientboundCloseFormPacket());
        autoReconnect();
    }
}

void Session::deliverRelogPacket(const Packet &packet) {
    auto &from = relogServer_ != nullptr ? *relogServer_ : *server_;
    auto payload = encode(packet);
    if (!processPacket(PacketDirection::ServerToClient, packet.getId(), payload, from, player_)) {
        player_.sendRaw(payload);
    }
}

void Session::sendTitle(int type, const std::string &text, int stay) {
    SetTitlePacket title;
    title.mType = static_cast<SetTitlePacket::Type>(type);
    title.mText = text;
    title.mFadeInTime = 0;
    title.mStayTime = stay;
    title.mFadeOutTime = 0;
    player_.send(title);
}

void Session::scheduleRelogShots(bool rising) {
    const auto now = std::chrono::steady_clock::now();
    relogShots_.clear();
    constexpr size_t count = std::size(kRelogShotHeights);
    if (rising) {
        for (size_t index = 0; index < count; ++index) {
            relogShots_.push_back({now + kRelogShotInterval * static_cast<int>(index), kRelogShotHeights[index]});
        }
        return;
    }
    for (size_t index = 0; index < count; ++index) {
        relogShots_.push_back({now + kRelogShotDescent * static_cast<int>(index), kRelogShotHeights[count - 1 - index]});
    }
    relogShots_.push_back({now + kRelogShotDescent * static_cast<int>(count), -1.0f});
}

void Session::relogShotsTick() {
    const auto now = std::chrono::steady_clock::now();
    while (!relogShots_.empty() && now >= relogShots_.front().at) {
        const float height = relogShots_.front().height;
        relogShots_.erase(relogShots_.begin());
        if (height < 0.0f) {
            automation_.camera.release(*this, CameraOwner::Relog);
            continue;
        }
        const auto &player = world_.player();
        if (!automation_.camera.acquire(*this, CameraOwner::Relog)) {
            continue;
        }
        automation_.camera.look(*this, CameraOwner::Relog,
                                {player.position.x, player.position.y + height, player.position.z}, 180.0f, 90.0f,
                                {kRelogShotEase, CameraEase::EaseInOutCubic});
        player_.flush();
    }
}

void Session::relogCountdownTick() {
    if (relogSecondsLeft_ <= 1) {
        return;
    }
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(relogStepAt_ -
                                                                           std::chrono::steady_clock::now());
    const int seconds = static_cast<int>((left.count() + 999) / 1000);
    if (seconds < relogSecondsLeft_ && seconds >= 1) {
        relogSecondsLeft_ = seconds;
        sendTitle(kTitleTitle, chat::code('6') + trf(*this, "Relogging in {0}s", {std::to_string(seconds)}), kCountdownStay);
        player_.flush();
    }
}

void Session::writeRelogCover() {
    UpdateClientInputLocksPacket locks;
    locks.mLockComponentData = kRelogLocks;
    player_.send(locks);
    if (!transferring_) {
        sendTitle(kTitleTimes, {}, kCoverStay);
        sendTitle(kTitleTitle, chat::code('6') + tr(*this, "Relogging..."), 0);
    }
    player_.flush();
}

void Session::restoreRelogCover() {
    UpdateClientInputLocksPacket locks;
    locks.mLockComponentData = 0;
    player_.send(locks);
    sendTitle(kTitleClear, {}, 0);
    player_.flush();
}

}
