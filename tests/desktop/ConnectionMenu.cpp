#include "solar/desktop/servers/ServerMenu.h"
#include "solar/network/session/Session.h"
#include "Network/Auth/XboxLiveConfig.h"
#include "Protocol/ProtocolInfo.h"
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace solar;
using namespace solar::desktop;

void check(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

int main() {
    MinecraftAuthentication auth(XboxLiveConfig::android(), "", ProtocolInfo::MINECRAFT_VERSION_NETWORK);
    ServerHistory history;
    history.recentServers = {"example.org:19133"};
    std::atomic<bool> cancel{false};
    std::ostringstream output;
    auto *previousOutput = std::cout.rdbuf(output.rdbuf());
    auto *previousInput = std::cin.rdbuf();
    try {
        auto select = [&](const std::string &input) {
            std::istringstream stream(input);
            std::cin.clear();
            std::cin.rdbuf(stream.rdbuf());
            auto selection = chooseConnection(history, auth, cancel);
            std::cin.rdbuf(previousInput);
            std::cin.clear();
            return selection;
        };
        check(!select("0\n"), "Exit did not return");
        check(output.str().find("Realm") != std::string::npos && output.str().find("Friend World") != std::string::npos,
              "desktop menu lost Realms or friend worlds");
        auto featured = select("3\n1\n1\n");
        check(featured && featured->rememberServer && featured->target.server && featured->target.server->transport == Transport::RakNet,
              "featured server no longer selects a RakNet route");
        auto recent = select("3\n2\n1\n");
        check(recent && recent->target.address == "example.org:19133", "recent server lost its port");
        auto custom = select("3\n3\nlocalhost:19134\n");
        check(custom && custom->target.server && custom->target.server->host == "localhost" &&
                  custom->target.server->port == 19134, "custom server was resolved incorrectly");
        auto secure = select("3\n3\nhttps://[::1]\n");
        check(secure && secure->target.address == "https://[::1]:443", "desktop rejected an HTTPS NetherNet address");
        SessionOptions direct;
        secure->target.applyTo(direct);
        check(direct.target.transport == Transport::NetherNet && direct.target.endpoint == "https://[::1]:443" &&
                  direct.target.host == "::1" && direct.target.port == 443 && !direct.configureConnection,
              "URL destination did not retain its endpoint in the session settings");
        ResolvedTarget realm;
        realm.connection.mTransportLayer = TransportLayer::NetherNet;
        realm.connection.mSignalingType = NetherNetSignalingType::WebSocket;
        realm.connection.mNetworkId = "fixture-realm";
        SessionOptions realmOptions;
        realm.applyTo(realmOptions);
        check(static_cast<bool>(realmOptions.configureConnection), "Realm route lost its session configuration");
        ClientConnectionSettings realmSettings;
        realmOptions.configureConnection(realmSettings);
        check(realmSettings.mNetherNet.mNetworkId == "fixture-realm" &&
                  realmSettings.mNetherNet.mSignalingType == NetherNetSignalingType::WebSocket,
              "Realm route was treated as a direct HTTP endpoint");
        check(!select("1\n2\nnot a realm code!\n0\n"), "invalid Realm invite did not return to the menu");
        check(output.str().find("Invalid Realm invite") != std::string::npos, "invalid invite was silently accepted");
        check(!select("1\n0\n3\n0\n0\n"), "submenu Back navigation failed");
        check(!select("3\n0\n"), "closed stdin caused an endless menu loop");
        cancel.store(true);
        check(!select("3\n1\n1\n"), "cancelled menu continued selecting a server");
        std::cout.rdbuf(previousOutput);
        std::cout << "Desktop connection menu regression tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cin.rdbuf(previousInput);
        std::cout.rdbuf(previousOutput);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
