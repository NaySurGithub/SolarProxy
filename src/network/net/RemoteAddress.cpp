#include "solar/network/net/RemoteAddress.h"

#include "Network/RakNetRemotePeer.h"

#include <memory>

namespace solar {

std::string remoteAddress(const BedrockConnection &connection) {
    const auto peer = std::dynamic_pointer_cast<RakNetRemotePeer>(connection.getTransport());
    if (peer == nullptr) {
        return {};
    }
    return peer->getNetworkIdentifier().getAddress();
}

}
