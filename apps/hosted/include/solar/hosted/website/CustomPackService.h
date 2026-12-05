#pragma once

#include "solar/game/schematic/Schematic.h"
#include "solar/network/packs/ResourcePack.h"
#include "solar/services/website/WebsiteClient.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace solar::hosted {

class CustomPackService {
public:
    explicit CustomPackService(const WebsiteClient &website);

    std::vector<std::shared_ptr<const ResourcePack>> packsFor(const std::string &userId);
    std::shared_ptr<const LoadedSchematic> schematicFor(const std::string &userId);
    void sweepExpired();

private:
    struct Descriptor {
        std::string id;
        std::string uuid;
        std::string name;
        std::string version;
        std::string sha256;
        uint64_t size = 0;
    };

    struct CacheEntry {
        std::string fingerprint;
        std::vector<std::shared_ptr<const ResourcePack>> packs;
        uint64_t size = 0;
        std::chrono::steady_clock::time_point expiresAt;
        std::chrono::steady_clock::time_point lastUsed;
    };

    struct SchematicEntry {
        std::string fingerprint;
        std::shared_ptr<const LoadedSchematic> loaded;
        std::chrono::steady_clock::time_point expiresAt;
    };

    std::vector<Descriptor> list(const std::string &userId) const;
    std::shared_ptr<const ResourcePack> download(const std::string &userId, const Descriptor &descriptor) const;
    static std::string fingerprint(const std::vector<Descriptor> &descriptors);
    void store(const std::string &userId, CacheEntry entry);

    const WebsiteClient &website_;
    std::mutex mutex_;
    std::map<std::string, CacheEntry> cache_;
    std::mutex schematicsMutex_;
    std::map<std::string, SchematicEntry> schematics_;
};

}
