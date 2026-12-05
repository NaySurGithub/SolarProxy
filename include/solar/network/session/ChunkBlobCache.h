#pragma once

#include "solar/game/world/BlockPalette.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>

class ClientCacheBlobStatusPacket;
class ClientCacheMissResponsePacket;
class LevelChunkPacket;

namespace solar {

class ChunkBlobCache {
public:
    static constexpr size_t kBlobLimit = 8192;

    bool enabled() const;
    void setClientSupport(bool supported);
    bool apply(LevelChunkPacket &packet, const BlockPalette &palette, int biomeSections);
    bool answer(const ClientCacheBlobStatusPacket &status, ClientCacheMissResponsePacket &response) const;

private:
    void store(uint64_t hash, std::string payload);

    std::unordered_map<uint64_t, std::string> blobs_;
    std::deque<uint64_t> order_;
    bool enabled_ = false;
};

}
