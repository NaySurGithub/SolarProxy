#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/game/world/Biomes.h"
#include "solar/game/world/BlockPalette.h"
#include "solar/game/world/SubChunk.h"
#include "solar/game/world/Coordinates.h"

#include "Core/Math/Vector3f.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

class ChangeDimensionPacket;
class DimensionDataPacket;
class NetworkChunkPublisherUpdatePacket;
class StartGamePacket;
class UpdateBlockPacket;
class UpdateSubChunkBlocksPacket;

namespace solar {

struct HeightRange {
    int baseSubChunk = 0;
    int subChunkCount = 0;

    int minimumY() const;
    int maximumY() const;
};

enum class BlockLookupResult {
    NotLoaded,
    UnknownId,
    Found
};

struct BlockLookup {
    BlockLookupResult result = BlockLookupResult::NotLoaded;
    uint32_t networkId = kImplicitAir;
    const BlockState *state = nullptr;

    bool found() const;
};

class BlockWorld {
public:
    static bool observes(PacketDirection direction, MinecraftPacketIds id);
    void observe(PacketDirection direction, const Packet &packet);

    const BlockPalette &palette() const;
    int dimension() const;
    uint64_t revision() const;
    uint64_t columnRevision(int chunkX, int chunkZ) const;
    HeightRange heightRange(int dimension) const;
    size_t loadedColumns() const;

    bool isLoaded(int x, int y, int z) const;
    bool uniformAirSection(int chunkX, int subChunkY, int chunkZ) const;
    std::optional<uint32_t> networkId(int x, int y, int z, size_t layer = 0) const;
    BlockLookup blockAt(int x, int y, int z, size_t layer = 0) const;
    std::optional<uint32_t> biomeAt(int x, int y, int z) const;
    std::vector<BlockPos> find(const Vector3f &center, int radius,
                               const std::function<bool(const BlockState &)> &predicate) const;
    std::vector<BlockPos> findLoaded(const std::function<bool(const BlockState &)> &predicate) const;
    uint32_t airNetworkId() const;
    std::optional<LevelChunkPacket> encodeLevelChunk(int chunkX, int chunkZ, const NetworkIdMapper &map) const;
    std::optional<SubChunkPacket> encodeSubChunks(int chunkX, int chunkZ, const NetworkIdMapper &map) const;
    std::vector<UpdateSubChunkBlocksPacket> encodeChangedBlocks(int chunkX, int chunkZ, const NetworkIdMapper &map,
                                                                bool mapped) const;
    void forEachColumn(const std::function<void(int chunkX, int chunkZ, uint64_t revision)> &visit) const;
    std::vector<BlockPos> findInColumn(int chunkX, int chunkZ,
                                       const std::function<bool(const BlockState &)> &predicate) const;

private:
    struct Column {
        std::map<int, SubChunk> subChunks;
        bool complete = false;
        uint64_t revision = 0;
        std::optional<std::string> tail;
        std::optional<int32_t> requestLimit;
        std::map<int, BiomeStorage> biomes;
    };

    using ColumnKey = std::pair<int, int>;

    void replaceColumn(const ColumnKey &key, Column column);
    void eraseColumn(const ColumnKey &key);
    void collect(const ColumnKey &key, const Column &column, const std::function<bool(const BlockState &)> &predicate,
                 std::vector<BlockPos> &result) const;
    void replaceSection(int x, int y, int z, std::optional<SubChunk> section);
    void startGame(const StartGamePacket &packet);
    void dimensionData(const DimensionDataPacket &packet);
    void levelChunk(const LevelChunkPacket &packet);
    void subChunk(const SubChunkPacket &packet);
    void updateBlock(const UpdateBlockPacket &packet);
    void updateSubChunkBlocks(const UpdateSubChunkBlocksPacket &packet);
    void publisherUpdate(const NetworkChunkPublisherUpdatePacket &packet);
    void changeDimension(const ChangeDimensionPacket &packet);
    void setBlock(int x, int y, int z, size_t layer, uint32_t networkId);
    const SubChunk *subChunkAt(int chunkX, int subChunkY, int chunkZ, bool &airIfMissing) const;

    BlockPalette palette_;
    std::map<ColumnKey, Column> columns_;
    std::array<std::optional<HeightRange>, 3> serverRanges_;
    int dimension_ = 0;
    uint64_t revision_ = 0;
};

}
