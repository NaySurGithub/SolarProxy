#pragma once

#include "solar/core/Logger.h"
#include "solar/network/packs/ResourcePack.h"

#include "Network/Client/ClientNetworkSystem.h"

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ResourcePackChunkRequestPacket;
class ResourcePackClientResponsePacket;

namespace solar {

class ResourcePackRelay {
public:
    enum class Stage {
        AwaitingOffer,
        Offered,
        StackSent,
        Completed
    };

    ResourcePackRelay(BedrockConnection &player, const Logger &logger);

    ResourcePackRelay(const ResourcePackRelay &) = delete;
    ResourcePackRelay &operator=(const ResourcePackRelay &) = delete;

    void inject(std::vector<std::shared_ptr<const ResourcePack>> packs, bool required);
    void attach(ResourcePackCallbacks &callbacks);
    void setPlayerFilter(std::function<bool(MinecraftPacketIds, const std::string &)> filter);
    Stage stage() const;
    bool completed() const;
    std::function<bool()> attachRelog(ResourcePackCallbacks &callbacks) const;

private:
    struct PendingChunk {
        std::shared_ptr<const ResourcePack> pack;
        uint32_t index = 0;
    };

    bool forwardToPlayer(MinecraftPacketIds id, const std::string &payload, std::string &error);
    bool forwardToServer(BedrockConnection &server, bool &activity, bool &completed, std::string &error);
    bool handlePlayerPacket(BedrockConnection &server, const std::string &payload, std::string &error);
    bool handleClientResponse(BedrockConnection &server, const std::string &payload, std::string &error);
    bool queueChunkRequest(const ResourcePackChunkRequestPacket &request, std::string &error);
    void injectIntoOffer(const std::string &payload);
    void injectIntoStack(const std::string &payload);
    void serveQueuedChunks();
    std::shared_ptr<const ResourcePack> findInjected(const std::string &packReference) const;
    bool isServerPack(const std::string &uuid) const;

    BedrockConnection &player_;
    const Logger &logger_;
    Stage stage_ = Stage::AwaitingOffer;
    std::vector<std::shared_ptr<const ResourcePack>> injected_;
    bool injectedRequired_ = false;
    bool serverOfferDecoded_ = false;
    std::vector<ResourcePackOffer> serverOffers_;
    std::optional<std::vector<ResourcePackOffer>> serverStack_;
    std::map<std::string, uint32_t> nextChunk_;
    std::deque<PendingChunk> pendingChunks_;
    std::function<bool(MinecraftPacketIds, const std::string &)> playerFilter_;
};

}
