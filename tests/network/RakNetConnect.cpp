#include "Network/Client/RakNetClient.h"
#include "Network/RakPeerHelper.h"
#include "RakNet/RakNetSocket2.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using Clock = std::chrono::steady_clock;
static unsigned short unusedPort() {
    RakNet::RakNetSocket2 socket;
    if (socket.Bind("::", 0, AF_INET6) != RakNet::BR_SUCCESS) throw std::runtime_error("Cannot reserve loopback port");
    return socket.GetBoundAddress().GetPort();
}
int main() {
    const auto port = unusedPort();
    auto *server = RakNet::RakPeerInterface::GetInstance();
    std::atomic<bool> started{false};
    std::thread delayed([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(6500));
        ConnectionDefinition definition;
        definition.mPort = port;
        definition.mMaxNumConnections = 1;
        RakPeerHelper helper(nullptr);
        started = helper.peerStartup(server, definition, RakPeerHelper::PeerPurpose::Server) == RakNet::RAKNET_STARTED;
    });
    RakNetClient client;
    std::string error;
    const auto begin = Clock::now();
    const bool connected = client.connect("127.0.0.1", port, 10000, nullptr, error);
    const auto elapsed = Clock::now() - begin;
    delayed.join();
    client.close();
    server->Shutdown(0);
    RakNet::RakPeerInterface::DestroyInstance(server);
    if (!started || !connected || elapsed < std::chrono::milliseconds(6500))
        throw std::runtime_error("Must continue past the former six-second retry limit: " + error);

    const auto silentPort = unusedPort();
    RakNetClient cancelled;
    std::atomic<bool> cancel{false};
    std::thread cancellation([&] { std::this_thread::sleep_for(std::chrono::milliseconds(50)); cancel = true; });
    const auto cancelBegin = Clock::now();
    const bool cancelResult = cancelled.connect("127.0.0.1", silentPort, 30000, &cancel, error);
    cancellation.join();
    if (cancelResult || error.find("cancel") == std::string::npos || Clock::now() - cancelBegin > std::chrono::seconds(2))
        throw std::runtime_error("Cancellation must stay immediate: " + error);
    RakNetClient timed;
    const auto timeoutBegin = Clock::now();
    if (timed.connect("127.0.0.1", silentPort, 200, nullptr, error) || error.find("timed out") == std::string::npos ||
        Clock::now() - timeoutBegin > std::chrono::seconds(2))
        throw std::runtime_error("Short caller timeout must be respected: " + error);
    std::cout << "RakNet delayed handshake, cancellation and deadline checks passed\n";
}
