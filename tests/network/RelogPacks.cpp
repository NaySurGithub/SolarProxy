#include "solar/network/packs/ResourcePackRelay.h"
#include "solar/network/session/RelogRedirect.h"

#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Protocol/Packets/ResourcePackStackPacket.h"
#include "Protocol/Packets/ResourcePacksInfoPacket.h"
#include "Protocol/Packets/TransferPacket.h"

#include <stdexcept>
#include <utility>

namespace {

class LocalPeer : public NetworkPeer {
public:
    void sendPacket(const std::string &, Reliability, Compressibility) override {}
    DataStatus receivePacket(std::string &) override { return DataStatus::NoData; }
    NetworkStatus getNetworkStatus() const override { return {}; }
};

void check(bool result, const char *message) {
    if (!result) {
        throw std::runtime_error(message);
    }
}

std::string payload(const Packet &packet, const BedrockConnection &connection) {
    BinaryStream stream;
    packet.writeWithHeader(stream, connection.getCodecContext());
    return stream.getBuffer();
}

}

int main() {
    BedrockConnection player(BedrockConnection::Side::Server, std::make_shared<LocalPeer>());
    BedrockConnection server(BedrockConnection::Side::Client, std::make_shared<LocalPeer>());
    const solar::Logger logger;
    solar::ResourcePackRelay relay(player, logger);
    ResourcePackCallbacks callbacks;
    relay.attach(callbacks);

    std::string error;
    ResourcePacksInfoPacket offer;
    ResourcePacksInfoPacket::Entry entry;
    entry.mPackId = Uuid::fromString("32336a66-a91d-465c-8363-fabf97475092");
    entry.mPackVersion = "1.0.0";
    entry.mPackSize = 1024;
    entry.mContentKey = "fixture-content-key";
    entry.mSubPackName = "offered";
    offer.mResourcePackInfos.push_back(entry);
    entry.mPackId = Uuid::fromString("85676aaa-5bbf-4f3d-b607-5ae105eaf748");
    offer.mResourcePackInfos.push_back(entry);
    check(callbacks.mRelayPacket(offer.getId(), payload(offer, server), server, error), "pack offer was refused");

    ResourcePackStackPacket stack;
    const auto activeId = offer.mResourcePackInfos.front().mPackId.toString();
    stack.mResourcePacks.push_back({activeId, "1.0.0", "selected"});
    stack.mResourcePacks.push_back({"4a7cdd0a-3ca4-4826-9840-6aa5c05339bb", "1.0.0", {}});
    check(callbacks.mRelayPacket(stack.getId(), payload(stack, server), server, error), "pack stack was refused");

    const auto matchesStack = [&](const ResourcePacksInfoPacket &destinationOffer,
                                  const ResourcePackStackPacket &destinationStack) {
        ResourcePackCallbacks relog;
        const auto matches = relay.attachRelog(relog);
        check(relog.mRelayPacket(destinationOffer.getId(), payload(destinationOffer, server), server, error),
              "destination offer was refused");
        check(relog.mRelayPacket(destinationStack.getId(), payload(destinationStack, server), server, error),
              "destination stack was refused");
        return matches();
    };
    check(!matchesStack(offer, stack), "unconfirmed packs were exposed to relog");

    ResourcePackClientResponsePacket response;
    response.mStatus = ResourcePackClientResponsePacket::Status::Completed;
    player.deferRaw(payload(response, player));
    bool activity = false;
    bool complete = false;
    check(callbacks.mRelayTick(server, activity, complete, error) && complete, "pack handshake did not finish");
    TransferPacket transfer;
    transfer.mAddress = "[::1]";
    transfer.mPort = 32769;
    server.deferRaw(payload(offer, server));
    server.deferRaw(payload(transfer, server));
    const auto redirect = solar::readRelogRedirect(server);
    check(redirect && redirect->host == "::1" && redirect->port == 32769,
          "early redirect lost the IPv6 address or unsigned port");
    check(!solar::readRelogRedirect(server), "empty handshake queue produced a redirect");

    check(matchesStack(offer, stack), "relog did not reuse the completed stack");
    auto changed = stack;
    changed.mResourcePacks.front().mSubPackName = entry.mSubPackName;
    check(!matchesStack(offer, changed), "relog reused the offered subpack instead of the selected one");
    changed = stack;
    std::swap(changed.mResourcePacks.front(), changed.mResourcePacks.back());
    check(!matchesStack(offer, changed), "relog reused a reordered stack");
    changed = stack;
    changed.mResourcePacks.pop_back();
    check(!matchesStack(offer, changed), "relog ignored the removal of a stack-only pack");
    changed = stack;
    changed.mResourcePacks.push_back({entry.mPackId.toString(), entry.mPackVersion, entry.mSubPackName});
    check(!matchesStack(offer, changed), "relog reused a pack that was offered but never activated");

    auto changedOffer = offer;
    changedOffer.mResourcePackInfos.front().mPackSize++;
    check(!matchesStack(changedOffer, stack), "relog reused a different pack size");
    changedOffer = offer;
    changedOffer.mResourcePackInfos.front().mContentKey = "other-fixture-key";
    check(!matchesStack(changedOffer, stack), "relog reused a different pack encryption key");
}
