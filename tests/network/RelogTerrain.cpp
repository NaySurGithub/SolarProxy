#include "solar/game/world/Biomes.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/network/session/ChunkBlobCache.h"

#include "Protocol/Packets/UpdateBlockPacket.h"
#include "solar/network/session/RelogTerrain.h"

#include <map>
#include <stdexcept>

static void check(bool result, const char *message) {
    if (!result) {
        throw std::runtime_error(message);
    }
}

static void checkChunk(int dimension, int base, int sections, int biome) {
    const auto chunk = solar::emptyRelogChunk(dimension, -1, 2, sections);
    check(chunk && chunk->mChunkX == -1 && chunk->mChunkZ == 2 && chunk->mDimension == dimension,
          "transition chunk coordinates or dimension are incorrect");
    check(chunk->mSubChunksLength == 0 && !chunk->mCachingEnabled && !chunk->mRequestSubChunks,
          "transition column must be an uncached full announcement with zero block sections");
    std::map<int, solar::BiomeStorage> decoded;
    check(solar::decodeBiomes(chunk->mData, 0, base, sections, decoded), "transition biomes did not decode");
    check(decoded.size() == static_cast<size_t>(sections), "transition column has the wrong biome section count");
    for (const auto &[y, storage] : decoded) {
        check(storage.at(0) == static_cast<uint32_t>(biome), "unexpected transition biome");
    }
    check(chunk->mData.size() == static_cast<size_t>(sections + 2) && chunk->mData.back() == 0,
          "border count must follow the final biome section");
}

static void checkBiomeUpdatePreservesTerrain() {
    solar::BlockWorld world;
    auto chunk = solar::emptyRelogChunk(0, 0, 0, 24).value();
    world.observe(solar::PacketDirection::ServerToClient, chunk);

    UpdateBlockPacket update;
    update.mBlockPosition = {0, 0, 0};
    update.mRuntimeId = 42;
    update.mDataLayer = 0;
    world.observe(solar::PacketDirection::ServerToClient, update);
    check(world.networkId(0, 0, 0) == 42, "fixture did not load a non-air block");

    chunk.mClientBiomeUpdate = true;
    world.observe(solar::PacketDirection::ServerToClient, chunk);
    check(world.networkId(0, 0, 0) == 42, "a biome update replaced loaded terrain");

    solar::ChunkBlobCache cache;
    cache.setClientSupport(true);
    check(!cache.apply(chunk, world.palette(), 24) && !chunk.mCachingEnabled,
          "biome updates must retain their original payload");
}

int main() {
    checkBiomeUpdatePreservesTerrain();
    for (int current = 0; current < 3; ++current) {
        for (int destination = 0; destination < 3; ++destination) {
            const int reset = solar::relogResetDimension(current, destination);
            check(reset >= 0 && reset < 3 && reset != current && reset != destination,
                  "reset dimension must differ from both ends of a transition");
        }
    }

    check(solar::relogChunkCoordinate(-0.25f) == -1 && solar::relogChunkCoordinate(-16.25f) == -2 &&
          solar::relogChunkCoordinate(-16.0f) == -1 && solar::relogChunkCoordinate(15.75f) == 0 &&
          solar::relogChunkCoordinate(16.0f) == 1, "incorrect chunk coordinate at a block boundary");
    checkChunk(0, -4, 24, 1);
    checkChunk(1, 0, 8, 8);
    checkChunk(2, 0, 16, 9);
    checkChunk(0, -8, 40, 1);
    check(!solar::emptyRelogChunk(0, 0, 0, 0) && !solar::emptyRelogChunk(0, 0, 0, 257),
          "invalid biome section count was accepted");
}
