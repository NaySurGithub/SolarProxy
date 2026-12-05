#include "solar/network/session/RelogRedirect.h"

#include "Network/BedrockConnection.h"
#include "Protocol/Packets/TransferPacket.h"

#include <stdexcept>

namespace solar {

Target targetFromTransfer(const TransferPacket &packet) {
    if (packet.mHasGatheringsConfigurationJoinInfo) {
        throw std::invalid_argument("Gatherings transfers require a new client session");
    }
    const auto port = static_cast<uint16_t>(packet.mPort);
    const auto &address = packet.mAddress;
    const bool bareIpv6 = address.find(':') != std::string::npos && address.front() != '[';
    const auto host = bareIpv6 ? "[" + address + "]" : address;
    return Target::parse(host + ":" + std::to_string(port == 0 ? kDefaultBedrockPort : port), Transport::RakNet);
}

std::optional<Target> readRelogRedirect(BedrockConnection &connection) {
    std::string payload;
    for (int count = 0; count < 256 && connection.receiveRaw(payload); ++count) {
        MinecraftPacketIds id;
        if (!BedrockConnection::peekPacketId(payload, id) || id != MinecraftPacketIds::Transfer) {
            continue;
        }
        const auto packet = std::dynamic_pointer_cast<TransferPacket>(connection.decode(std::move(payload)));
        if (!packet) {
            throw std::invalid_argument("Invalid transfer during login");
        }
        return targetFromTransfer(*packet);
    }
    return std::nullopt;
}

}
