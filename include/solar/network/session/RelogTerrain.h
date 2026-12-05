#pragma once

#include "Protocol/Packets/LevelChunkPacket.h"

#include <optional>

namespace solar {

int relogResetDimension(int currentDimension, int destinationDimension);
int relogChunkCoordinate(float position);
std::optional<LevelChunkPacket> emptyRelogChunk(int dimension, int chunkX, int chunkZ, int biomeSections);

}
