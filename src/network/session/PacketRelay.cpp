#include "solar/network/session/PacketRelay.h"

namespace solar {

size_t relayPackets(BedrockConnection &from, BedrockConnection &to, const RelayBudget &budget,
                    const PacketFilter &drop) {
    std::string payload;
    size_t packets = 0;
    size_t bytes = 0;
    while (packets < static_cast<size_t>(budget.maximumPackets) && bytes < budget.maximumBytes) {
        if (!from.receiveRaw(payload)) {
            break;
        }
        bytes += payload.size();
        ++packets;
        if (drop && drop(payload)) {
            continue;
        }
        to.sendRaw(payload);
    }
    return packets;
}

}
