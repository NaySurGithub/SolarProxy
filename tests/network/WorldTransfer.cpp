#include "solar/network/net/NetherNetEndpoint.h"
#include "solar/network/proxy/ProxyRunner.h"
#include "solar/network/session/RelogTerrain.h"

#include "Network/Client/ClientNetworkSystem.h"
#include "Network/Server/BedrockListener.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/ChunkRadiusUpdatedPacket.h"
#include "Protocol/Packets/DisconnectPacket.h"
#include "Protocol/Packets/ItemRegistryPacket.h"
#include "Protocol/Packets/PlayStatusPacket.h"
#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Protocol/Packets/ResourcePackStackPacket.h"
#include "Protocol/Packets/ResourcePacksInfoPacket.h"
#include "Protocol/Packets/ServerboundLoadingScreenPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/TransferPacket.h"
#include "Protocol/ProtocolInfo.h"
#include "RakNet/RakNetSocket2.h"

#include <rtc/peerconnection.hpp>

#include <chrono>
#include <future>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr int kSourceChunkX = 11;
constexpr int kDestinationChunkX = 22;
constexpr int kRedirectChunkX = 33;
constexpr char kRejectedReason[] = "Transfer test refused the destination login";

enum class Handshake { Spawn, Reject, Redirect, RequirePack, ChangeStack };

struct Threads {
    std::atomic<bool> stop{false};
    std::vector<std::thread> workers;

    ~Threads() {
        stop = true;
        for (auto &worker : workers) {
            worker.join();
        }
    }
};

class TransferObserver final : public solar::SessionDelegate {
public:
    void onServerTransferCompleted(solar::Session &, const std::string &, const std::string &) override {
        completed = true;
    }

    std::atomic<bool> completed{false};
};

class RunningSession {
public:
    RunningSession(IncomingConnection incoming, solar::SessionOptions options)
        : session_(1, std::move(incoming), std::move(options), {}, {}),
          thread_([this] { session_.run(); }) {
    }

    ~RunningSession() {
        session_.cancel();
        thread_.join();
    }

private:
    solar::Session session_;
    std::thread thread_;
};

uint16_t allocatePort(std::set<uint16_t> &used) {
    for (;;) {
        RakNet::RakNetSocket2 socket;
        if (socket.Bind("::", 0, AF_INET6) != RakNet::BR_SUCCESS) {
            throw std::runtime_error("Cannot reserve a port for the transfer test");
        }
        const auto port = socket.GetBoundAddress().GetPort();
        if (used.insert(port).second) {
            return port;
        }
    }
}

void listen(BedrockListener &listener, uint16_t port, uint16_t portV6, bool manualPacks = false) {
    ListenerSettings settings;
    settings.mPort = port;
    settings.mPortV6 = portV6;
    settings.mGameVersion = ProtocolInfo::MINECRAFT_VERSION_NETWORK;
    settings.mProtocolVersion = ProtocolInfo::CURRENT_PROTOCOL;
    settings.mPublishSession = false;
    settings.mDeferResourcePacks = manualPacks;
    std::string error;
    if (!listener.listen(settings, error)) {
        throw std::runtime_error(error);
    }
}

void checkProxyListener() {
    std::set<uint16_t> ports;
    solar::ProxyOptions options;
    options.listenPort = allocatePort(ports);
    options.listenPortV6 = allocatePort(ports);
    const auto endpoint = solar::endpointUrl("127.0.0.1", options.listenPort);
    const solar::ProxyRunner proxy(options);
    const auto status = solar::queryEndpoint(endpoint, 2000);
    if (!status || status->protocol != ProtocolInfo::CURRENT_PROTOCOL || status->name != options.serverName) {
        throw std::runtime_error("SolarProxy did not advertise its NetherNet listener");
    }
    // The WebRTC socket binds only when an offer arrives, after HTTP discovery has succeeded.
    rtc::Configuration configuration;
    configuration.enableIceUdpMux = true;
    configuration.portRangeBegin = options.listenPort;
    configuration.portRangeEnd = options.listenPort;
    configuration.disableAutoNegotiation = true;
    rtc::PeerConnection peer(configuration);
    const auto channel = peer.createDataChannel("listener port check");
    peer.setLocalDescription();
}

void sendTransfer(BedrockConnection &connection, uint16_t port) {
    TransferPacket transfer;
    transfer.mAddress = "127.0.0.1";
    transfer.mPort = port;
    connection.send(transfer);
}

bool waitForPackResponse(BedrockConnection &connection, const std::atomic<bool> &stop,
                         ResourcePackClientResponsePacket::Status status) {
    const auto deadline = Clock::now() + 5s;
    while (!stop && !connection.isClosed() && Clock::now() < deadline) {
        connection.update();
        while (auto packet = connection.receive()) {
            const auto response = std::dynamic_pointer_cast<ResourcePackClientResponsePacket>(packet);
            if (response && response->mStatus == status) {
                return true;
            }
        }
        std::this_thread::sleep_for(5ms);
    }
    return false;
}

void serve(BedrockListener &listener, const std::atomic<bool> &stop, const std::atomic<bool> &sourceObserved,
           int chunkX, uint16_t transferPort, Handshake handshake = Handshake::Spawn) {
    IncomingConnection incoming;
    while (!stop && !listener.accept(incoming, 100)) {}
    if (stop) {
        return;
    }
    auto &connection = *incoming.mConnection;
    if (handshake == Handshake::ChangeStack) {
        connection.send(ResourcePacksInfoPacket());
        connection.flush();
        if (!waitForPackResponse(connection, stop, ResourcePackClientResponsePacket::Status::HaveAllPacks)) {
            return;
        }
        ResourcePackStackPacket stack;
        stack.mResourcePacks.push_back({"32336a66-a91d-465c-8363-fabf97475092", "1.0.0", "extra"});
        connection.send(stack);
        connection.flush();
        if (!waitForPackResponse(connection, stop, ResourcePackClientResponsePacket::Status::Completed)) {
            return;
        }
    }
    if (handshake == Handshake::RequirePack) {
        ResourcePacksInfoPacket packs;
        packs.mForcedToAccept = true;
        ResourcePacksInfoPacket::Entry entry;
        entry.mPackId = Uuid::fromString("32336a66-a91d-465c-8363-fabf97475092");
        entry.mPackVersion = "1.0.0";
        entry.mPackSize = 1024;
        packs.mResourcePackInfos.push_back(std::move(entry));
        connection.send(packs);
    } else if (handshake == Handshake::Reject) {
        DisconnectPacket disconnect;
        disconnect.mKickMessage = kRejectedReason;
        disconnect.mFilteredMessage = kRejectedReason;
        connection.send(disconnect);
    } else {
        StartGamePacket game;
        game.mRuntimeActorId = chunkX;
        game.mUniqueActorId = chunkX;
        game.mPlayerPosition = {0, 64, 0};
        game.mDimensionId = 0;
        game.mLevelName = "Transfer test";
        connection.send(game);
        if (handshake == Handshake::Redirect) {
            sendTransfer(connection, transferPort);
        } else {
            connection.send(ItemRegistryPacket());
            ChunkRadiusUpdatedPacket radius;
            radius.mRadius = 4;
            connection.send(radius);
            PlayStatusPacket spawn;
            spawn.mStatus = PlayStatusPacket::Status::PlayerSpawn;
            connection.send(spawn);
        }
    }
    connection.flush();

    const auto chunk = solar::emptyRelogChunk(0, chunkX, 0, 24).value();
    auto nextChunk = Clock::now();
    while (!stop && !connection.isClosed()) {
        connection.update();
        std::string incomingPayload;
        while (connection.receiveRaw(incomingPayload)) {}
        const auto now = Clock::now();
        if (handshake == Handshake::Spawn) {
            if (now >= nextChunk) {
                connection.send(chunk);
                nextChunk = now + 250ms;
            }
            if (transferPort && sourceObserved) {
                sendTransfer(connection, transferPort);
                transferPort = 0;
            }
        }
        connection.flush();
        std::this_thread::sleep_for(5ms);
    }
}

}

int main(int argc, char **argv) {
    const std::string_view scenario = argc > 1 ? argv[1] : "direct";
    if (scenario == "listener") {
        checkProxyListener();
        return 0;
    }
    const bool requiresPack = scenario == "required-pack";
    const bool changesStack = scenario == "changed-stack";
    const bool rejects = scenario == "rejected" || requiresPack || changesStack;
    const bool redirects = scenario == "redirect";
    if (!rejects && !redirects && scenario != "direct") {
        throw std::invalid_argument("Unknown transfer test scenario");
    }

    std::set<uint16_t> ports;
    const auto sourcePort = allocatePort(ports);
    const auto destinationPort = allocatePort(ports);
    BedrockListener source, destination, redirect;
    listen(source, sourcePort, allocatePort(ports));
    listen(destination, destinationPort, allocatePort(ports), requiresPack || changesStack);
    const auto redirectPort = redirects ? allocatePort(ports) : 0;
    if (redirects) {
        listen(redirect, redirectPort, allocatePort(ports));
    }

    const auto clientPort = allocatePort(ports);
    BedrockListener clientIngress;
    listen(clientIngress, clientPort, allocatePort(ports), true);

    const auto observer = std::make_shared<TransferObserver>();
    solar::SessionOptions options;
    options.target = solar::Target::parse("127.0.0.1:" + std::to_string(sourcePort), solar::Transport::RakNet);
    options.delegate = observer;

    std::atomic<bool> sourceObserved{false};
    Threads threads;
    threads.workers.emplace_back([&] {
        serve(source, threads.stop, sourceObserved, kSourceChunkX, redirects ? redirectPort : destinationPort);
    });
    threads.workers.emplace_back([&] {
        Handshake handshake = Handshake::Spawn;
        if (requiresPack) {
            handshake = Handshake::RequirePack;
        } else if (changesStack) {
            handshake = Handshake::ChangeStack;
        } else if (rejects) {
            handshake = Handshake::Reject;
        }
        serve(destination, threads.stop, sourceObserved, kDestinationChunkX, 0, handshake);
    });
    if (redirects) {
        threads.workers.emplace_back([&] {
            serve(redirect, threads.stop, sourceObserved, kRedirectChunkX, destinationPort, Handshake::Redirect);
        });
    }
    ClientConnectionSettings settings;
    settings.mHost = "127.0.0.1";
    settings.mPort = clientPort;
    settings.mProtocolVersion = ProtocolInfo::CURRENT_PROTOCOL;
    settings.mGameVersion = ProtocolInfo::MINECRAFT_VERSION_NETWORK;
    settings.mIdentity.mDisplayName = "TransferProbe";
    settings.mChunkRadius = 4;
    settings.mTimeoutMs = 10000;
    auto dialing = std::async(std::launch::async, [&settings] { return ClientNetworkSystem::dial(settings); });
    IncomingConnection incoming;
    if (!clientIngress.accept(incoming, static_cast<int>(settings.mTimeoutMs))) {
        throw std::runtime_error("Transfer test client did not reach proxy login");
    }
    const RunningSession session(std::move(incoming), std::move(options));
    auto result = dialing.get();
    if (!result.mConnection) {
        throw std::runtime_error(result.mError);
    }

    auto &client = *result.mConnection;
    int dimensionChanges = 0;
    bool rejectionObserved = false;
    std::string_view expectedError = kRejectedReason;
    if (requiresPack) {
        expectedError = "required resource packs have no download handler";
    } else if (changesStack) {
        expectedError = "destination resource pack stack differs from the active stack";
    }
    const auto deadline = Clock::now() + 15s;
    while (!client.isClosed() && !threads.stop && Clock::now() < deadline) {
        client.update();
        while (auto packet = client.receive()) {
            if (const auto change = std::dynamic_pointer_cast<ChangeDimensionPacket>(packet)) {
                ++dimensionChanges;
                ServerboundLoadingScreenPacket end;
                end.mType = ServerboundLoadingScreenPacket::Type::EndLoadingScreen;
                end.mHasLoadingScreenId = change->mHasLoadingScreenId;
                end.mLoadingScreenId = change->mLoadingScreenId;
                client.send(end);
                client.flush();
            }
            if (const auto text = std::dynamic_pointer_cast<TextPacket>(packet)) {
                if (text->mMessage.find(expectedError) != std::string::npos) {
                    rejectionObserved = true;
                }
            }
            if (const auto chunk = std::dynamic_pointer_cast<LevelChunkPacket>(packet)) {
                if (chunk->mChunkX == kSourceChunkX && dimensionChanges == 0) {
                    sourceObserved = true;
                    if (rejects && rejectionObserved && !observer->completed) {
                        return 0;
                    }
                }
                if (!rejects && chunk->mChunkX == kDestinationChunkX && sourceObserved && dimensionChanges == 2 &&
                    observer->completed) {
                    return 0;
                }
            }
        }
        std::this_thread::sleep_for(5ms);
    }

    if (rejects) {
        throw std::runtime_error("The original connection did not receive terrain after the destination refused login: " +
                                 client.getDisconnectReason());
    }
    throw std::runtime_error("Destination chunk did not arrive on the original connection after two dimension changes: " +
                             client.getDisconnectReason());
}
