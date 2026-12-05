#include "solar/network/session/RelogTerrain.h"

#include <cmath>
#include <limits>

namespace solar {

int relogResetDimension(int currentDimension, int destinationDimension) {
    for (int dimension : {0, 1, 2}) {
        if (dimension != currentDimension && dimension != destinationDimension) {
            return dimension;
        }
    }
    return 0;
}

int relogChunkCoordinate(float position) {
    return static_cast<int>(std::floor(static_cast<double>(position) / 16.0));
}

std::optional<LevelChunkPacket> emptyRelogChunk(int dimension, int chunkX, int chunkZ, int biomeSections) {
    if (biomeSections < 1 || biomeSections > std::numeric_limits<uint8_t>::max() + 1) {
        return std::nullopt;
    }

    const int biome = dimension == 1 ? 8 : dimension == 2 ? 9 : 1;
    BinaryStream payload;
    payload.putByte(1);
    payload.putVarInt(biome);
    for (int section = 1; section < biomeSections; ++section) {
        payload.putByte(0xff);
    }
    payload.putByte(0);

    LevelChunkPacket chunk;
    chunk.mChunkX = chunkX;
    chunk.mChunkZ = chunkZ;
    chunk.mDimension = dimension;
    chunk.mSubChunksLength = 0;
    chunk.mCachingEnabled = false;
    chunk.mRequestSubChunks = false;
    chunk.mSubChunkLimit = 0;
    chunk.mData = payload.getBuffer();
    return chunk;
}

}
