#include "solar/hosted/website/CustomPackService.h"

#include "solar/core/Hash.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <set>
#include <stdexcept>

namespace solar::hosted {
namespace {

constexpr size_t kMaximumPacks = 10;
constexpr uint64_t kMaximumPackSize = 256ull * 1024ull * 1024ull;
constexpr uint64_t kMaximumTotalSize = 250ull * 1024ull * 1024ull;
constexpr uint64_t kMaximumCacheSize = 512ull * 1024ull * 1024ull;
constexpr size_t kMaximumListResponse = 1024 * 1024;
constexpr std::chrono::minutes kCacheLifetime{10};
constexpr int kHttpOk = 200;
constexpr int kHttpNotFound = 404;
constexpr uint64_t kMaximumSchematicSize = 64ull * 1024ull * 1024ull;
constexpr size_t kMaximumSchematicMetadata = 64 * 1024;

bool isHex(const std::string &value) {
    return std::all_of(value.begin(), value.end(), [](unsigned char character) {
        return std::isxdigit(character);
    });
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

}

CustomPackService::CustomPackService(const WebsiteClient &website) : website_(website) {
}

std::vector<CustomPackService::Descriptor> CustomPackService::list(const std::string &userId) const {
    const auto response = website_.get("/api/internal/resource-packs/" + WebsiteClient::escapePath(userId),
                                       website_.signature("resource-pack:list:" + userId + ":"),
                                       kMaximumListResponse);
    if (response.mStatus != kHttpOk) {
        throw std::runtime_error("Resource pack list returned HTTP " + std::to_string(response.mStatus));
    }
    const auto root = json::parse(response.mBody);
    const auto *packs = root == nullptr ? nullptr : root->get("packs");
    if (packs == nullptr || !packs->isArray()) {
        throw std::runtime_error("Resource pack list is invalid");
    }
    if (packs->mArray.size() > kMaximumPacks) {
        throw std::runtime_error("Resource pack list exceeds " + std::to_string(kMaximumPacks) + " packs");
    }
    std::vector<Descriptor> descriptors;
    std::set<std::string> seen;
    uint64_t total = 0;
    for (const auto &item : packs->mArray) {
        Descriptor descriptor;
        descriptor.id = item->get("id") ? item->get("id")->string() : std::string();
        descriptor.uuid = lower(item->get("uuid") ? item->get("uuid")->string() : std::string());
        descriptor.name = item->get("name") ? item->get("name")->string() : std::string();
        descriptor.version = item->get("version") ? item->get("version")->string() : std::string();
        descriptor.sha256 = lower(item->get("sha256") ? item->get("sha256")->string() : std::string());
        descriptor.size = item->get("size") ? static_cast<uint64_t>(item->get("size")->number()) : 0;
        if (descriptor.id.size() != 32 || descriptor.sha256.size() != 64 || !isHex(descriptor.id) ||
            !isHex(descriptor.sha256) || descriptor.size < 1 || descriptor.size > kMaximumPackSize ||
            descriptor.uuid.size() != 36) {
            throw std::runtime_error("Resource pack metadata is invalid");
        }
        if (!seen.insert(descriptor.uuid).second) {
            throw std::runtime_error("Resource pack list contains duplicate UUID " + descriptor.uuid);
        }
        total += descriptor.size;
        if (total > kMaximumTotalSize) {
            throw std::runtime_error("Resource pack list exceeds the total size limit");
        }
        descriptors.push_back(std::move(descriptor));
    }
    return descriptors;
}

std::shared_ptr<const ResourcePack> CustomPackService::download(const std::string &userId,
                                                                const Descriptor &descriptor) const {
    const auto response = website_.get("/api/internal/resource-packs/" + WebsiteClient::escapePath(userId) + "/" +
                                           WebsiteClient::escapePath(descriptor.id),
                                       website_.signature("resource-pack:download:" + userId + ":" + descriptor.id),
                                       static_cast<size_t>(descriptor.size) + 1);
    if (response.mStatus != kHttpOk) {
        throw std::runtime_error("Resource pack " + descriptor.name + " returned HTTP " +
                                 std::to_string(response.mStatus));
    }
    if (response.mBody.size() != descriptor.size) {
        throw std::runtime_error("Resource pack " + descriptor.name + " has an invalid download size");
    }
    if (!hash::constantTimeEquals(hash::toHex(hash::sha256(response.mBody)), descriptor.sha256)) {
        throw std::runtime_error("Resource pack " + descriptor.name + " failed checksum verification");
    }
    auto pack = ResourcePack::fromArchive(response.mBody);
    if (pack->uuid() != descriptor.uuid || pack->version() != descriptor.version) {
        throw std::runtime_error("Resource pack " + descriptor.name + " manifest changed after upload");
    }
    return pack;
}

std::string CustomPackService::fingerprint(const std::vector<Descriptor> &descriptors) {
    std::string material;
    for (const auto &descriptor : descriptors) {
        material += descriptor.id + descriptor.uuid + descriptor.version + descriptor.sha256 +
                    std::to_string(descriptor.size);
    }
    return hash::toHex(hash::sha256(material));
}

std::vector<std::shared_ptr<const ResourcePack>> CustomPackService::packsFor(const std::string &userId) {
    const auto descriptors = list(userId);
    const auto key = fingerprint(descriptors);
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto cached = cache_.find(userId);
        if (cached != cache_.end() && cached->second.fingerprint == key && now < cached->second.expiresAt) {
            cached->second.lastUsed = now;
            return cached->second.packs;
        }
    }
    CacheEntry entry;
    entry.fingerprint = key;
    for (const auto &descriptor : descriptors) {
        entry.packs.push_back(download(userId, descriptor));
        entry.size += descriptor.size;
    }
    entry.expiresAt = now + kCacheLifetime;
    entry.lastUsed = now;
    auto packs = entry.packs;
    store(userId, std::move(entry));
    return packs;
}

void CustomPackService::store(const std::string &userId, CacheEntry entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    cache_[userId] = std::move(entry);
    for (;;) {
        uint64_t total = 0;
        for (const auto &[id, cached] : cache_) {
            total += cached.size;
        }
        if (total <= kMaximumCacheSize) {
            return;
        }
        auto oldest = cache_.end();
        for (auto iterator = cache_.begin(); iterator != cache_.end(); ++iterator) {
            if (iterator->first != userId && (oldest == cache_.end() || iterator->second.lastUsed < oldest->second.lastUsed)) {
                oldest = iterator;
            }
        }
        if (oldest == cache_.end()) {
            return;
        }
        cache_.erase(oldest);
    }
}

std::shared_ptr<const LoadedSchematic> CustomPackService::schematicFor(const std::string &userId) {
    const auto metadata = website_.get("/api/internal/schematics/" + WebsiteClient::escapePath(userId),
                                       website_.signature("resource-pack:schematic:" + userId + ":"),
                                       kMaximumSchematicMetadata);
    if (metadata.mStatus == kHttpNotFound) {
        std::lock_guard<std::mutex> lock(schematicsMutex_);
        schematics_.erase(userId);
        return nullptr;
    }
    if (metadata.mStatus != kHttpOk) {
        throw std::runtime_error("schematic metadata returned HTTP " + std::to_string(metadata.mStatus));
    }
    const auto root = json::parse(metadata.mBody);
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("decode schematic metadata: invalid document");
    }
    const auto sha256 = lower(root->get("sha256") ? root->get("sha256")->string() : std::string());
    const auto size = root->get("size") ? static_cast<int64_t>(root->get("size")->number()) : 0;
    const bool legacyGrass = root->get("legacyGrass") != nullptr && root->get("legacyGrass")->boolean();
    if (size <= 0 || static_cast<uint64_t>(size) > kMaximumSchematicSize) {
        throw std::runtime_error("schematic has an invalid size " + std::to_string(size));
    }
    const auto key = sha256 + ":" + (legacyGrass ? "true" : "false");
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(schematicsMutex_);
        const auto cached = schematics_.find(userId);
        if (cached != schematics_.end() && cached->second.fingerprint == key) {
            cached->second.expiresAt = now + kCacheLifetime;
            return cached->second.loaded;
        }
    }
    const auto download = website_.get("/api/internal/schematics/" + WebsiteClient::escapePath(userId) + "/file",
                                       website_.signature("resource-pack:schematic-download:" + userId + ":"),
                                       static_cast<size_t>(size) + 1);
    if (download.mStatus != kHttpOk) {
        throw std::runtime_error("schematic download returned HTTP " + std::to_string(download.mStatus));
    }
    if (static_cast<int64_t>(download.mBody.size()) != size) {
        throw std::runtime_error("schematic has an invalid download size");
    }
    if (!hash::constantTimeEquals(hash::toHex(hash::sha256(download.mBody)), sha256)) {
        throw std::runtime_error("schematic failed checksum verification");
    }
    auto loaded = buildSchematic(download.mBody, legacyGrass);
    std::lock_guard<std::mutex> lock(schematicsMutex_);
    schematics_[userId] = {key, loaded, now + kCacheLifetime};
    return loaded;
}

void CustomPackService::sweepExpired() {
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(schematicsMutex_);
        for (auto iterator = schematics_.begin(); iterator != schematics_.end();) {
            iterator = now >= iterator->second.expiresAt ? schematics_.erase(iterator) : std::next(iterator);
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto iterator = cache_.begin(); iterator != cache_.end();) {
        if (now >= iterator->second.expiresAt) {
            iterator = cache_.erase(iterator);
        } else {
            ++iterator;
        }
    }
}

}
