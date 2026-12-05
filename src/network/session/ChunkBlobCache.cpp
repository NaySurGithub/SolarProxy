#include "solar/network/session/ChunkBlobCache.h"
#include "solar/game/world/SubChunk.h"

#include "Protocol/Packets/ClientCacheBlobStatusPacket.h"
#include "Protocol/Packets/ClientCacheMissResponsePacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace solar {
namespace {

constexpr uint64_t kPrime1 = 11400714785074694791ull;
constexpr uint64_t kPrime2 = 14029467366897019727ull;
constexpr uint64_t kPrime3 = 1609587929392839161ull;
constexpr uint64_t kPrime4 = 9650029242287828579ull;
constexpr uint64_t kPrime5 = 2870177450012600261ull;
constexpr uint8_t kReusedBiomeSection = 0x7f;
constexpr uint8_t kMaxBiomeBits = 32;
constexpr uint32_t kMaximumSubChunks = 64;
constexpr uint8_t kEmptyEntities = 0x00;
constexpr uint8_t kCompoundTag = 0x0a;

uint64_t rotateLeft(uint64_t value, int bits) {
    return (value << bits) | (value >> (64 - bits));
}

uint64_t read64(const uint8_t *data) {
    uint64_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

uint32_t read32(const uint8_t *data) {
    uint32_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

uint64_t hashRound(uint64_t accumulator, uint64_t input) {
    accumulator += input * kPrime2;
    accumulator = rotateLeft(accumulator, 31);
    return accumulator * kPrime1;
}

uint64_t mergeRound(uint64_t accumulator, uint64_t value) {
    accumulator ^= hashRound(0, value);
    return accumulator * kPrime1 + kPrime4;
}

uint64_t xxHash64(const std::string &input) {
    const auto *data = reinterpret_cast<const uint8_t *>(input.data());
    const size_t length = input.size();
    const uint8_t *end = data + length;
    uint64_t hash = 0;
    if (length >= 32) {
        uint64_t v1 = kPrime1 + kPrime2;
        uint64_t v2 = kPrime2;
        uint64_t v3 = 0;
        uint64_t v4 = 0 - kPrime1;
        const uint8_t *limit = end - 32;
        do {
            v1 = hashRound(v1, read64(data));
            v2 = hashRound(v2, read64(data + 8));
            v3 = hashRound(v3, read64(data + 16));
            v4 = hashRound(v4, read64(data + 24));
            data += 32;
        } while (data <= limit);
        hash = rotateLeft(v1, 1) + rotateLeft(v2, 7) + rotateLeft(v3, 12) + rotateLeft(v4, 18);
        hash = mergeRound(hash, v1);
        hash = mergeRound(hash, v2);
        hash = mergeRound(hash, v3);
        hash = mergeRound(hash, v4);
    } else {
        hash = kPrime5;
    }
    hash += static_cast<uint64_t>(length);
    while (data + 8 <= end) {
        hash ^= hashRound(0, read64(data));
        hash = rotateLeft(hash, 27) * kPrime1 + kPrime4;
        data += 8;
    }
    if (data + 4 <= end) {
        hash ^= static_cast<uint64_t>(read32(data)) * kPrime1;
        hash = rotateLeft(hash, 23) * kPrime2 + kPrime3;
        data += 4;
    }
    while (data < end) {
        hash ^= static_cast<uint64_t>(*data) * kPrime5;
        hash = rotateLeft(hash, 11) * kPrime1;
        ++data;
    }
    hash ^= hash >> 33;
    hash *= kPrime2;
    hash ^= hash >> 29;
    hash *= kPrime3;
    hash ^= hash >> 32;
    return hash;
}

bool readVarInt(const std::string &data, size_t &offset, int32_t &out) {
    uint32_t value = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (offset >= data.size()) {
            return false;
        }
        const auto byte = static_cast<uint8_t>(data[offset++]);
        value |= uint32_t(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) {
            out = static_cast<int32_t>(value >> 1) ^ -static_cast<int32_t>(value & 1);
            return true;
        }
    }
    return false;
}

bool skipBiomeSection(const std::string &data, size_t &offset) {
    if (offset >= data.size()) {
        return false;
    }
    const auto bits = static_cast<uint8_t>(static_cast<uint8_t>(data[offset++]) >> 1);
    if (bits == kReusedBiomeSection) {
        return true;
    }
    if (bits > kMaxBiomeBits) {
        return false;
    }
    size_t words = 0;
    if (bits != 0) {
        words = 4096 / (32 / bits);
        if (bits == 3 || bits == 5 || bits == 6) {
            ++words;
        }
    }
    if (data.size() - offset < words * 4) {
        return false;
    }
    offset += words * 4;
    int32_t entries = 1;
    if (bits != 0 && (!readVarInt(data, offset, entries) || entries <= 0)) {
        return false;
    }
    for (int32_t index = 0; index < entries; ++index) {
        int32_t entry = 0;
        if (!readVarInt(data, offset, entry)) {
            return false;
        }
    }
    return true;
}

std::optional<size_t> skipBiomes(const std::string &data, size_t offset, int sections) {
    for (int index = 0; index < sections; ++index) {
        if (!skipBiomeSection(data, offset)) {
            return std::nullopt;
        }
    }
    return offset;
}

bool validTail(const std::string &data, size_t offset) {
    if (offset >= data.size()) {
        return false;
    }
    const size_t border = static_cast<uint8_t>(data[offset]);
    const size_t entities = offset + 1 + border;
    if (entities > data.size()) {
        return false;
    }
    if (entities == data.size()) {
        return true;
    }
    const auto first = static_cast<uint8_t>(data[entities]);
    return (first == kEmptyEntities && entities + 1 == data.size()) || first == kCompoundTag;
}

}

bool ChunkBlobCache::enabled() const {
    return enabled_;
}

void ChunkBlobCache::setClientSupport(bool supported) {
    enabled_ = supported;
}

bool ChunkBlobCache::apply(LevelChunkPacket &packet, const BlockPalette &palette, int biomeSections) {
    if (!enabled_ || packet.mCachingEnabled || packet.mRequestSubChunks || packet.mClientBiomeUpdate ||
        packet.mSubChunksLength > kMaximumSubChunks) {
        return false;
    }
    const auto &payload = packet.mData;
    const auto *data = reinterpret_cast<const uint8_t *>(payload.data());
    std::vector<std::string> pieces;
    pieces.reserve(packet.mSubChunksLength + 1);
    size_t offset = 0;
    for (uint32_t index = 0; index < packet.mSubChunksLength; ++index) {
        SubChunk section;
        std::optional<int> sectionY;
        size_t consumed = 0;
        if (!SubChunk::decode(data + offset, payload.size() - offset, palette, section, sectionY, consumed)) {
            return false;
        }
        pieces.push_back(payload.substr(offset, consumed));
        offset += consumed;
    }
    const size_t biomeStart = offset;
    std::optional<size_t> biomeEnd;
    for (const int sections : {std::max(biomeSections, 1), static_cast<int>(packet.mSubChunksLength)}) {
        const auto end = sections > 0 ? skipBiomes(payload, biomeStart, sections) : std::nullopt;
        if (end && validTail(payload, *end)) {
            biomeEnd = end;
            break;
        }
    }
    if (!biomeEnd) {
        return false;
    }
    offset = *biomeEnd;
    pieces.push_back(payload.substr(biomeStart, offset - biomeStart));
    std::string tail = payload.substr(offset);

    std::vector<uint64_t> hashes;
    hashes.reserve(pieces.size());
    for (auto &piece : pieces) {
        const uint64_t hash = xxHash64(piece);
        store(hash, std::move(piece));
        hashes.push_back(hash);
    }
    packet.mCachingEnabled = true;
    packet.mBlobIds = std::move(hashes);
    packet.mData = std::move(tail);
    return true;
}

bool ChunkBlobCache::answer(const ClientCacheBlobStatusPacket &status, ClientCacheMissResponsePacket &response) const {
    response.mBlobs.clear();
    for (const uint64_t hash : status.mNaks) {
        const auto found = blobs_.find(hash);
        if (found != blobs_.end()) {
            response.mBlobs.emplace_back(hash, found->second);
        }
    }
    return !response.mBlobs.empty();
}

void ChunkBlobCache::store(uint64_t hash, std::string payload) {
    if (blobs_.count(hash) != 0) {
        return;
    }
    blobs_.emplace(hash, std::move(payload));
    order_.push_back(hash);
    while (order_.size() > kBlobLimit) {
        blobs_.erase(order_.front());
        order_.pop_front();
    }
}

}
