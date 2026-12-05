#include "solar/network/packs/ResourcePackRelay.h"

#include "Protocol/Packets/ResourcePackChunkDataPacket.h"
#include "Protocol/Packets/ResourcePackChunkRequestPacket.h"
#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Protocol/Packets/ResourcePackDataInfoPacket.h"
#include "Protocol/Packets/ResourcePackStackPacket.h"
#include "Protocol/Packets/ResourcePacksInfoPacket.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace solar {
namespace {

constexpr std::string_view kLogCategory = "packs";
constexpr int kMaximumPlayerPacketsPerTick = 64;
constexpr size_t kChunksServedPerTick = 2;
constexpr size_t kMaxRelogOffers = 32;
constexpr uint64_t kMaxRelogPackBytes = 512ull * 1024 * 1024;

using ResponseStatus = ResourcePackClientResponsePacket::Status;

bool isKnownStatus(ResponseStatus status) {
    return status >= ResponseStatus::Refused && status <= ResponseStatus::Completed;
}

std::pair<std::string, std::string> splitPackReference(const std::string &reference) {
    const auto separator = reference.find('_');
    if (separator == std::string::npos) {
        return {reference, {}};
    }
    return {reference.substr(0, separator), reference.substr(separator + 1)};
}

bool sameArchive(const ResourcePackOffer &a, const ResourcePackOffer &b) {
    return a.mPackId == b.mPackId && a.mPackVersion == b.mPackVersion &&
           a.mPackSize == b.mPackSize && a.mContentKey == b.mContentKey;
}

ResourcePackOffer packOffer(const ResourcePacksInfoPacket::Entry &entry) {
    ResourcePackOffer offer;
    offer.mPackId = entry.mPackId.toString();
    offer.mPackVersion = entry.mPackVersion;
    offer.mPackSize = entry.mPackSize;
    offer.mContentKey = entry.mContentKey;
    offer.mSubPackName = entry.mSubPackName;
    return offer;
}

std::vector<ResourcePackOffer> orderedStack(const ResourcePackStackPacket &stack,
                                           const std::vector<ResourcePackOffer> &offers) {
    std::vector<ResourcePackOffer> active;
    active.reserve(stack.mResourcePacks.size());
    for (const auto &entry : stack.mResourcePacks) {
        const auto sameIdAndVersion = [&entry](const ResourcePackOffer &offer) {
            return offer.mPackId == entry.mPackId && offer.mPackVersion == entry.mPackVersion;
        };
        auto offered = std::find_if(offers.begin(), offers.end(), [&](const ResourcePackOffer &offer) {
            return sameIdAndVersion(offer) && offer.mSubPackName == entry.mSubPackName;
        });
        if (offered == offers.end()) {
            offered = std::find_if(offers.begin(), offers.end(), sameIdAndVersion);
        }
        auto &pack = active.emplace_back(offered == offers.end() ? ResourcePackOffer{} : *offered);
        pack.mPackId = entry.mPackId;
        pack.mPackVersion = entry.mPackVersion;
        pack.mSubPackName = entry.mSubPackName;
    }
    return active;
}

}

ResourcePackRelay::ResourcePackRelay(BedrockConnection &player, const Logger &logger)
    : player_(player), logger_(logger) {
}

void ResourcePackRelay::inject(std::vector<std::shared_ptr<const ResourcePack>> packs, bool required) {
    injected_ = std::move(packs);
    injectedRequired_ = required;
}

void ResourcePackRelay::attach(ResourcePackCallbacks &callbacks) {
    callbacks.mRelayPacket = [this](MinecraftPacketIds id, const std::string &payload, BedrockConnection &,
                                    std::string &error) {
        return forwardToPlayer(id, payload, error);
    };
    callbacks.mRelayTick = [this](BedrockConnection &server, bool &activity, bool &completed, std::string &error) {
        return forwardToServer(server, activity, completed, error);
    };
}

ResourcePackRelay::Stage ResourcePackRelay::stage() const {
    return stage_;
}

void ResourcePackRelay::setPlayerFilter(std::function<bool(MinecraftPacketIds, const std::string &)> filter) {
    playerFilter_ = std::move(filter);
}

bool ResourcePackRelay::completed() const {
    return stage_ == Stage::Completed;
}

std::function<bool()> ResourcePackRelay::attachRelog(ResourcePackCallbacks &callbacks) const {
    struct Negotiation {
        std::optional<std::vector<ResourcePackOffer>> offers;
        bool stackReceived = false;
        bool matches = false;
    };
    const auto negotiation = std::make_shared<Negotiation>();
    auto active = completed() ? serverStack_ : std::nullopt;
    if (stage_ == Stage::AwaitingOffer) {
        active.emplace();
    }
    negotiation->matches = active && active->empty();

    callbacks.mRelayPacket = [active, negotiation](MinecraftPacketIds id, const std::string &payload,
                                                   BedrockConnection &connection, std::string &error) {
        ResourcePackClientResponsePacket response;
        if (id == MinecraftPacketIds::ResourcePacksInfo && !negotiation->offers) {
            const auto offer = std::dynamic_pointer_cast<ResourcePacksInfoPacket>(connection.decode(payload));
            if (!offer || offer->mResourcePackInfos.size() > kMaxRelogOffers) {
                error = "invalid relog resource pack offer";
                return false;
            }
            auto &offers = negotiation->offers.emplace();
            uint64_t offeredBytes = 0;
            for (const auto &entry : offer->mResourcePackInfos) {
                if (entry.mPackSize > kMaxRelogPackBytes - offeredBytes) {
                    error = "resource pack stack exceeds memory budget";
                    return false;
                }
                offeredBytes += entry.mPackSize;
                auto pack = packOffer(entry);
                if (offer->mForcedToAccept && (!active || std::none_of(active->begin(), active->end(),
                        [&pack](const ResourcePackOffer &loaded) { return sameArchive(loaded, pack); }))) {
                    error = "required resource packs have no download handler";
                    return false;
                }
                offers.push_back(std::move(pack));
            }
            negotiation->matches = false;
            response.mStatus = ResponseStatus::HaveAllPacks;
        } else if (id == MinecraftPacketIds::ResourcePackStack && negotiation->offers && !negotiation->stackReceived) {
            const auto stack = std::dynamic_pointer_cast<ResourcePackStackPacket>(connection.decode(payload));
            if (!stack) {
                error = "invalid relog resource pack stack";
                return false;
            }
            const auto destination = orderedStack(*stack, *negotiation->offers);
            negotiation->matches = active && std::equal(active->begin(), active->end(), destination.begin(),
                destination.end(), [](const ResourcePackOffer &a, const ResourcePackOffer &b) {
                    return sameArchive(a, b) && a.mSubPackName == b.mSubPackName;
                });
            negotiation->stackReceived = true;
            response.mStatus = ResponseStatus::Completed;
        } else {
            error = "unexpected packet during relog resource pack negotiation";
            return false;
        }
        connection.send(response);
        connection.flush();
        return true;
    };
    callbacks.mRelayTick = [negotiation](BedrockConnection &, bool &, bool &completed, std::string &) {
        completed = negotiation->stackReceived;
        return true;
    };
    return [negotiation] { return negotiation->matches; };
}

std::shared_ptr<const ResourcePack> ResourcePackRelay::findInjected(const std::string &packReference) const {
    const auto [uuid, version] = splitPackReference(packReference);
    for (const auto &pack : injected_) {
        if (pack->uuid() == uuid && (version.empty() || pack->version() == version) && !isServerPack(uuid)) {
            return pack;
        }
    }
    return nullptr;
}

bool ResourcePackRelay::isServerPack(const std::string &uuid) const {
    return std::any_of(serverOffers_.begin(), serverOffers_.end(), [&uuid](const ResourcePackOffer &offer) {
        return offer.mPackId == uuid;
    });
}

bool ResourcePackRelay::forwardToPlayer(MinecraftPacketIds id, const std::string &payload, std::string &error) {
    if (id == MinecraftPacketIds::ResourcePacksInfo) {
        if (stage_ != Stage::AwaitingOffer) {
            error = "Target sent duplicate resource pack offers";
            return false;
        }
        stage_ = Stage::Offered;
        logger_.info(kLogCategory, "Forwarding server resource packs");
    } else if (stage_ == Stage::AwaitingOffer) {
        error = "Target sent resource pack data before its offer";
        return false;
    }
    if (id == MinecraftPacketIds::ResourcePackStack && stage_ == Stage::Offered) {
        stage_ = Stage::StackSent;
    }
    if (id == MinecraftPacketIds::ResourcePacksInfo) {
        injectIntoOffer(payload);
    } else if (id == MinecraftPacketIds::ResourcePackStack) {
        injectIntoStack(payload);
    } else {
        player_.sendRaw(payload);
    }
    player_.flush();
    return true;
}

void ResourcePackRelay::injectIntoOffer(const std::string &payload) {
    auto offer = std::dynamic_pointer_cast<ResourcePacksInfoPacket>(player_.decode(payload));
    if (offer == nullptr) {
        logger_.warning(kLogCategory, "Could not decode the server resource pack offer; relaying it unchanged");
        player_.sendRaw(payload);
        return;
    }
    serverOfferDecoded_ = true;
    serverOffers_.reserve(offer->mResourcePackInfos.size());
    for (const auto &entry : offer->mResourcePackInfos) {
        serverOffers_.push_back(packOffer(entry));
    }
    if (injected_.empty()) {
        player_.sendRaw(payload);
        return;
    }
    for (const auto &pack : injected_) {
        if (isServerPack(pack->uuid())) {
            continue;
        }
        ResourcePacksInfoPacket::Entry entry;
        entry.mPackId = Uuid::fromString(pack->uuid());
        entry.mPackVersion = pack->version();
        entry.mPackSize = pack->size();
        entry.mScripting = pack->hasScripts();
        entry.mAddonPack = pack->isAddon();
        offer->mResourcePackInfos.push_back(std::move(entry));
        offer->mHasAddonPacks = offer->mHasAddonPacks || pack->isAddon();
    }
    if (injectedRequired_) {
        offer->mForcedToAccept = true;
    }
    player_.send(*offer);
}

void ResourcePackRelay::injectIntoStack(const std::string &payload) {
    auto stack = std::dynamic_pointer_cast<ResourcePackStackPacket>(player_.decode(payload));
    if (stack == nullptr) {
        serverStack_.reset();
        logger_.warning(kLogCategory, "Could not decode the server resource pack stack; relaying it unchanged");
        player_.sendRaw(payload);
        return;
    }
    if (serverOfferDecoded_) {
        serverStack_ = orderedStack(*stack, serverOffers_);
    }
    if (injected_.empty()) {
        player_.sendRaw(payload);
        return;
    }
    std::vector<ResourcePackStackPacket::Entry> injected;
    for (const auto &pack : injected_) {
        const bool present = std::any_of(stack->mResourcePacks.begin(), stack->mResourcePacks.end(),
                                         [&pack](const ResourcePackStackPacket::Entry &entry) {
                                             return entry.mPackId == pack->uuid();
                                         });
        if (!present) {
            injected.push_back({pack->uuid(), pack->version(), {}});
        }
    }
    stack->mResourcePacks.insert(stack->mResourcePacks.begin(), injected.begin(), injected.end());
    if (injectedRequired_) {
        stack->mForcedToAccept = true;
    }
    player_.send(*stack);
}

bool ResourcePackRelay::forwardToServer(BedrockConnection &server, bool &activity, bool &completed,
                                        std::string &error) {
    player_.update();
    if (player_.isClosed()) {
        error = "Player disconnected during resource pack negotiation";
        return false;
    }
    std::string payload;
    for (int count = 0; count < kMaximumPlayerPacketsPerTick && player_.receiveRaw(payload); ++count) {
        activity = true;
        if (!handlePlayerPacket(server, payload, error)) {
            return false;
        }
    }
    if (!pendingChunks_.empty()) {
        activity = true;
        serveQueuedChunks();
    }
    server.flush();
    completed = this->completed();
    return true;
}

bool ResourcePackRelay::handlePlayerPacket(BedrockConnection &server, const std::string &payload,
                                           std::string &error) {
    MinecraftPacketIds id;
    if (!BedrockConnection::peekPacketId(payload, id)) {
        error = "Invalid packet during resource pack negotiation";
        return false;
    }
    if (playerFilter_ && playerFilter_(id, payload)) {
        return true;
    }
    if (id == MinecraftPacketIds::ResourcePackClientResponse) {
        return handleClientResponse(server, payload, error);
    }
    if (id == MinecraftPacketIds::ResourcePackChunkRequest && !injected_.empty()) {
        const auto request = std::dynamic_pointer_cast<ResourcePackChunkRequestPacket>(player_.decode(payload));
        if (request == nullptr) {
            error = "Invalid resource pack chunk request";
            return false;
        }
        if (findInjected(request->mPackId.toString()) != nullptr) {
            return queueChunkRequest(*request, error);
        }
    }
    server.sendRaw(payload);
    return true;
}

bool ResourcePackRelay::handleClientResponse(BedrockConnection &server, const std::string &payload,
                                             std::string &error) {
    auto response = std::dynamic_pointer_cast<ResourcePackClientResponsePacket>(player_.decode(payload));
    if (!response || !isKnownStatus(response->mStatus)) {
        error = "Invalid resource pack response";
        return false;
    }
    if (response->mStatus == ResponseStatus::Refused) {
        server.sendRaw(payload);
        server.flush();
        error = "Player declined server resource packs";
        return false;
    }
    if (response->mStatus == ResponseStatus::Completed) {
        if (stage_ < Stage::StackSent) {
            error = "Player completed packs before receiving their stack";
            return false;
        }
        stage_ = Stage::Completed;
    }
    if (response->mStatus != ResponseStatus::SendPacks || injected_.empty()) {
        server.sendRaw(payload);
        return true;
    }

    std::vector<std::string> remaining;
    bool served = false;
    for (const auto &reference : response->mPackIds) {
        const auto pack = findInjected(reference);
        if (pack == nullptr) {
            remaining.push_back(reference);
            continue;
        }
        served = true;
        nextChunk_[pack->uuid()] = 0;
        ResourcePackDataInfoPacket info;
        info.mPackId = Uuid::fromString(pack->uuid());
        info.mPackVersion = pack->version();
        info.mMaxChunkSize = static_cast<int64_t>(ResourcePack::kChunkSize);
        info.mChunkCount = pack->chunkCount();
        info.mCompressedPackSize = static_cast<int64_t>(pack->size());
        info.mHash = pack->sha256();
        info.mType = static_cast<ResourcePackType>(pack->packType());
        player_.send(info);
        logger_.debug(kLogCategory, "Serving injected resource pack " + pack->uuid());
    }
    player_.flush();
    if (served && remaining.empty()) {
        return true;
    }
    response->mPackIds = std::move(remaining);
    server.send(*response);
    return true;
}

bool ResourcePackRelay::queueChunkRequest(const ResourcePackChunkRequestPacket &request, std::string &error) {
    const auto pack = findInjected(request.mPackId.toString());
    const auto expected = nextChunk_.find(pack->uuid());
    if (expected == nextChunk_.end()) {
        error = "Resource pack " + pack->uuid() + " was not requested";
        return false;
    }
    if (request.mChunkIndex < 0 || static_cast<uint32_t>(request.mChunkIndex) != expected->second ||
        static_cast<uint32_t>(request.mChunkIndex) >= pack->chunkCount()) {
        error = "Unexpected resource pack chunk index " + std::to_string(request.mChunkIndex);
        return false;
    }
    ++expected->second;
    pendingChunks_.push_back({pack, static_cast<uint32_t>(request.mChunkIndex)});
    return true;
}

void ResourcePackRelay::serveQueuedChunks() {
    for (size_t served = 0; served < kChunksServedPerTick && !pendingChunks_.empty(); ++served) {
        const auto pending = std::move(pendingChunks_.front());
        pendingChunks_.pop_front();
        ResourcePackChunkDataPacket chunk;
        chunk.mPackId = Uuid::fromString(pending.pack->uuid());
        chunk.mPackVersion = pending.pack->version();
        chunk.mChunkIndex = static_cast<int32_t>(pending.index);
        chunk.mProgress = static_cast<int64_t>(pending.index) * static_cast<int64_t>(ResourcePack::kChunkSize);
        chunk.mData = std::string(pending.pack->chunk(pending.index));
        player_.send(chunk);
    }
    player_.flush();
}

}
