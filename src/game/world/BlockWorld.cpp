#include "solar/game/world/BlockWorld.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/DimensionDataPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/NetworkChunkPublisherUpdatePacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace solar {
namespace {

int chunkOf(int coordinate) {
    return coordinate >> 4;
}

bool chunkInView(int radius, int chunkX, int chunkZ, int centerX, int centerZ) {
    const int64_t view = std::max<int64_t>(int64_t(radius) + 1, 1);
    const int64_t dx = std::llabs(int64_t(centerX) - chunkX);
    const int64_t dz = std::llabs(int64_t(centerZ) - chunkZ);
    if (dx > view + 1 || dz > view + 1) {
        return false;
    }
    const float threshold = static_cast<float>(view) + 1.5f + 1.7320508f;
    return static_cast<float>(dx * dx + dz * dz) < threshold * threshold;
}

const std::array<std::pair<const char *, int>, 3> kDimensionNames = {{
    {"minecraft:overworld", 0},
    {"minecraft:nether", 1},
    {"minecraft:the_end", 2},
}};

}

int HeightRange::minimumY() const {
    return baseSubChunk * 16;
}

int HeightRange::maximumY() const {
    return (baseSubChunk + subChunkCount) * 16 - 1;
}

bool BlockLookup::found() const {
    return result == BlockLookupResult::Found;
}

bool BlockWorld::observes(PacketDirection direction, MinecraftPacketIds id) {
    if (direction == PacketDirection::ClientToServer) {
        return false;
    }
    switch (id) {
    case MinecraftPacketIds::StartGame:
    case MinecraftPacketIds::DimensionData:
    case MinecraftPacketIds::LevelChunk:
    case MinecraftPacketIds::SubChunk:
    case MinecraftPacketIds::UpdateBlock:
    case MinecraftPacketIds::UpdateSubChunkBlocks:
    case MinecraftPacketIds::NetworkChunkPublisherUpdate:
    case MinecraftPacketIds::ChangeDimension:
        return true;
    default:
        return false;
    }
}

void BlockWorld::observe(PacketDirection direction, const Packet &packet) {
    if (direction == PacketDirection::ClientToServer) {
        return;
    }
    switch (packet.getId()) {
    case MinecraftPacketIds::StartGame:
        startGame(static_cast<const StartGamePacket &>(packet));
        break;
    case MinecraftPacketIds::DimensionData:
        dimensionData(static_cast<const DimensionDataPacket &>(packet));
        break;
    case MinecraftPacketIds::LevelChunk:
        levelChunk(static_cast<const LevelChunkPacket &>(packet));
        break;
    case MinecraftPacketIds::SubChunk:
        subChunk(static_cast<const SubChunkPacket &>(packet));
        break;
    case MinecraftPacketIds::UpdateBlock:
        updateBlock(static_cast<const UpdateBlockPacket &>(packet));
        break;
    case MinecraftPacketIds::UpdateSubChunkBlocks:
        updateSubChunkBlocks(static_cast<const UpdateSubChunkBlocksPacket &>(packet));
        break;
    case MinecraftPacketIds::NetworkChunkPublisherUpdate:
        publisherUpdate(static_cast<const NetworkChunkPublisherUpdatePacket &>(packet));
        break;
    case MinecraftPacketIds::ChangeDimension:
        changeDimension(static_cast<const ChangeDimensionPacket &>(packet));
        break;
    default:
        break;
    }
}

const BlockPalette &BlockWorld::palette() const {
    return palette_;
}

uint64_t BlockWorld::revision() const {
    return revision_;
}

uint64_t BlockWorld::columnRevision(int chunkX, int chunkZ) const {
    const auto found = columns_.find({chunkX, chunkZ});
    return found == columns_.end() ? 0 : found->second.revision;
}

void BlockWorld::replaceColumn(const ColumnKey &key, Column column) {
    const auto found = columns_.find(key);
    if (found != columns_.end() && found->second.complete == column.complete && found->second.subChunks.size() == column.subChunks.size()) {
        bool same = true;
        for (const auto &[y, section] : column.subChunks) {
            const auto previous = found->second.subChunks.find(y);
            if (previous == found->second.subChunks.end() || !previous->second.equivalent(section)) { same = false; break; }
        }
        if (same) {
            if (!column.biomes.empty()) {
                found->second.biomes = std::move(column.biomes);
            }
            return;
        }
    }
    column.revision = ++revision_;
    columns_[key] = std::move(column);
}

void BlockWorld::eraseColumn(const ColumnKey &key) {
    if (columns_.erase(key)) ++revision_;
}

void BlockWorld::replaceSection(int x, int y, int z, std::optional<SubChunk> section) {
    auto &column = columns_[{x, z}];
    const auto old = column.subChunks.find(y);
    if (!section) {
        if (old != column.subChunks.end()) { column.subChunks.erase(old); column.revision = ++revision_; }
        return;
    }
    if (old != column.subChunks.end() && old->second.equivalent(*section)) return;
    column.subChunks[y] = std::move(*section);
    column.revision = ++revision_;
}

int BlockWorld::dimension() const {
    return dimension_;
}

size_t BlockWorld::loadedColumns() const {
    return columns_.size();
}

bool BlockWorld::isLoaded(int x, int y, int z) const {
    return networkId(x, y, z).has_value();
}

std::optional<uint32_t> BlockWorld::networkId(int x, int y, int z, size_t layer) const {
    bool airIfMissing = false;
    const auto *section = subChunkAt(chunkOf(x), chunkOf(y), chunkOf(z), airIfMissing);
    if (section != nullptr) {
        return section->networkId(layer, x, y, z);
    }
    if (airIfMissing) {
        return kImplicitAir;
    }
    return std::nullopt;
}

bool BlockWorld::uniformAirSection(int chunkX, int subChunkY, int chunkZ) const {
    bool airIfMissing = false;
    const auto *section = subChunkAt(chunkX, subChunkY, chunkZ, airIfMissing);
    const auto *storage = section == nullptr ? nullptr : section->layer(0);
    if (storage == nullptr) {
        return false;
    }
    const uint32_t first = storage->at(0);
    for (size_t index = 1; index < kBlocksPerSubChunk; ++index) {
        if (storage->at(index) != first) {
            return false;
        }
    }
    if (first == kImplicitAir) {
        return true;
    }
    const auto *state = palette_.state(first);
    return state != nullptr && state->name == "minecraft:air";
}

BlockLookup BlockWorld::blockAt(int x, int y, int z, size_t layer) const {
    BlockLookup lookup;
    const auto id = networkId(x, y, z, layer);
    if (!id) {
        return lookup;
    }
    lookup.networkId = *id;
    lookup.state = palette_.state(*id);
    lookup.result = lookup.state != nullptr ? BlockLookupResult::Found : BlockLookupResult::UnknownId;
    return lookup;
}

std::optional<uint32_t> BlockWorld::biomeAt(int x, int y, int z) const {
    const auto column = columns_.find({chunkOf(x), chunkOf(z)});
    if (column == columns_.end() || column->second.biomes.empty()) {
        return std::nullopt;
    }
    const auto &biomes = column->second.biomes;
    auto section = biomes.upper_bound(chunkOf(y));
    if (section != biomes.begin()) {
        --section;
    }
    return section->second.at(blockIndex(x & 15, y & 15, z & 15));
}

std::vector<BlockPos> BlockWorld::find(const Vector3f &center, int radius,
                                       const std::function<bool(const BlockState &)> &predicate) const {
    std::vector<std::pair<float, BlockPos>> matches;
    if (radius <= 0 || !predicate) {
        return {};
    }
    const int originX = static_cast<int>(std::floor(center.x));
    const int originY = static_cast<int>(std::floor(center.y));
    const int originZ = static_cast<int>(std::floor(center.z));
    const auto limit = static_cast<float>(radius) * static_cast<float>(radius);
    for (int chunkX = chunkOf(originX - radius); chunkX <= chunkOf(originX + radius); ++chunkX) {
        for (int chunkZ = chunkOf(originZ - radius); chunkZ <= chunkOf(originZ + radius); ++chunkZ) {
            for (int chunkY = chunkOf(originY - radius); chunkY <= chunkOf(originY + radius); ++chunkY) {
                bool airIfMissing = false;
                const auto *section = subChunkAt(chunkX, chunkY, chunkZ, airIfMissing);
                if (section == nullptr) {
                    continue;
                }
                for (int localX = 0; localX < 16; ++localX) {
                    for (int localZ = 0; localZ < 16; ++localZ) {
                        for (int localY = 0; localY < 16; ++localY) {
                            const int x = (chunkX << 4) + localX;
                            const int y = (chunkY << 4) + localY;
                            const int z = (chunkZ << 4) + localZ;
                            const auto dx = static_cast<float>(x - originX);
                            const auto dy = static_cast<float>(y - originY);
                            const auto dz = static_cast<float>(z - originZ);
                            const float range = dx * dx + dy * dy + dz * dz;
                            if (range > limit) {
                                continue;
                            }
                            const auto *state = palette_.state(section->networkId(0, x, y, z));
                            if (state != nullptr && predicate(*state)) {
                                matches.push_back({range, {x, y, z}});
                            }
                        }
                    }
                }
            }
        }
    }
    std::sort(matches.begin(), matches.end(), [](const auto &left, const auto &right) {
        return left.first < right.first;
    });
    std::vector<BlockPos> result;
    result.reserve(matches.size());
    for (const auto &match : matches) {
        result.push_back(match.second);
    }
    return result;
}

std::vector<BlockPos> BlockWorld::findLoaded(const std::function<bool(const BlockState &)> &predicate) const {
    std::vector<BlockPos> result;
    if (!predicate) {
        return result;
    }
    for (const auto &[key, column] : columns_) {
        collect(key, column, predicate, result);
    }
    return result;
}

uint32_t BlockWorld::airNetworkId() const {
    std::optional<uint32_t> air;
    palette_.forEachState([&air](uint32_t networkId, const BlockState &state) {
        if (!air && state.name == "minecraft:air") {
            air = networkId;
        }
    });
    return air.value_or(0);
}

std::optional<LevelChunkPacket> BlockWorld::encodeLevelChunk(int chunkX, int chunkZ,
                                                              const NetworkIdMapper &map) const {
    const auto found = columns_.find({chunkX, chunkZ});
    if (found == columns_.end() || !found->second.tail) {
        return std::nullopt;
    }
    const auto &column = found->second;
    if (column.requestLimit) {
        return std::nullopt;
    }
    const auto range = heightRange(dimension_);
    const uint32_t air = airNetworkId();
    int top = range.baseSubChunk - 1;
    for (const auto &[y, section] : column.subChunks) {
        top = std::max(top, y);
    }
    LevelChunkPacket packet;
    packet.mChunkX = chunkX;
    packet.mChunkZ = chunkZ;
    packet.mDimension = dimension_;
    packet.mCachingEnabled = false;
    packet.mRequestSubChunks = false;
    packet.mSubChunkLimit = 0;
    packet.mSubChunksLength = static_cast<uint32_t>(std::max(0, top - range.baseSubChunk + 1));
    const SubChunk empty;
    for (int y = range.baseSubChunk; y <= top; ++y) {
        const auto section = column.subChunks.find(y);
        packet.mData += (section == column.subChunks.end() ? empty : section->second).encode(y, air, map);
    }
    packet.mData += *column.tail;
    return packet;
}

std::optional<SubChunkPacket> BlockWorld::encodeSubChunks(int chunkX, int chunkZ, const NetworkIdMapper &map) const {
    const auto found = columns_.find({chunkX, chunkZ});
    if (found == columns_.end() || found->second.tail || found->second.subChunks.empty()) {
        return std::nullopt;
    }
    const uint32_t air = airNetworkId();
    SubChunkPacket packet;
    packet.mCacheEnabled = false;
    packet.mDimension = dimension_;
    packet.mCenterPosition = {chunkX, 0, chunkZ};
    for (const auto &[y, section] : found->second.subChunks) {
        SubChunkData entry;
        entry.mPosition = {0, y, 0};
        entry.mResult = SubChunkRequestResult::Success;
        entry.mHasData = true;
        entry.mData = section.encode(y, air, map);
        packet.mSubChunks.push_back(std::move(entry));
    }
    return packet;
}

std::vector<UpdateSubChunkBlocksPacket> BlockWorld::encodeChangedBlocks(int chunkX, int chunkZ,
                                                                         const NetworkIdMapper &map,
                                                                         bool mapped) const {
    constexpr uint32_t kNetworkUpdate = 2;
    std::vector<UpdateSubChunkBlocksPacket> packets;
    const auto found = columns_.find({chunkX, chunkZ});
    if (found == columns_.end() || !map) {
        return packets;
    }
    for (const auto &[y, section] : found->second.subChunks) {
        UpdateSubChunkBlocksPacket packet;
        packet.mPosition = {chunkX, y, chunkZ};
        for (int localX = 0; localX < 16; ++localX) {
            for (int localZ = 0; localZ < 16; ++localZ) {
                for (int localY = 0; localY < 16; ++localY) {
                    const int x = chunkX * 16 + localX;
                    const int blockY = y * 16 + localY;
                    const int z = chunkZ * 16 + localZ;
                    const uint32_t real = section.networkId(0, x, blockY, z);
                    const uint32_t replaced = map(real);
                    if (replaced == real) {
                        continue;
                    }
                    BlockChangeEntry entry;
                    entry.mPosition = {x, blockY, z};
                    entry.mRuntimeId = mapped ? replaced : real;
                    entry.mUpdateFlags = kNetworkUpdate;
                    packet.mStandardBlocks.push_back(entry);
                }
            }
        }
        if (!packet.mStandardBlocks.empty()) {
            packets.push_back(std::move(packet));
        }
    }
    return packets;
}

void BlockWorld::forEachColumn(const std::function<void(int chunkX, int chunkZ, uint64_t revision)> &visit) const {
    for (const auto &[key, column] : columns_) {
        visit(key.first, key.second, column.revision);
    }
}

std::vector<BlockPos> BlockWorld::findInColumn(int chunkX, int chunkZ,
                                               const std::function<bool(const BlockState &)> &predicate) const {
    std::vector<BlockPos> result;
    const auto found = columns_.find({chunkX, chunkZ});
    if (predicate && found != columns_.end()) {
        collect(found->first, found->second, predicate, result);
    }
    return result;
}

void BlockWorld::collect(const ColumnKey &key, const Column &column,
                         const std::function<bool(const BlockState &)> &predicate,
                         std::vector<BlockPos> &result) const {
    for (const auto &[chunkY, section] : column.subChunks) {
        const auto *storage = section.layer(0);
        if (storage == nullptr) {
            continue;
        }
        const bool candidate = std::any_of(storage->palette().begin(), storage->palette().end(),
                                           [this, &predicate](uint32_t id) {
                                               const auto *state = palette_.state(id);
                                               return state != nullptr && predicate(*state);
                                           });
        if (!candidate) {
            continue;
        }
        for (size_t index = 0; index < kBlocksPerSubChunk; ++index) {
            const auto *state = palette_.state(storage->at(index));
            if (state == nullptr || !predicate(*state)) {
                continue;
            }
            result.push_back({(key.first << 4) + static_cast<int>(index >> 8),
                              (chunkY << 4) + static_cast<int>(index & 15),
                              (key.second << 4) + static_cast<int>((index >> 4) & 15)});
        }
    }
}

HeightRange BlockWorld::heightRange(int dimension) const {
    if (dimension >= 0 && dimension < static_cast<int>(serverRanges_.size()) && serverRanges_[dimension]) {
        return *serverRanges_[dimension];
    }
    switch (dimension) {
    case 1:
        return {0, 8};
    case 2:
        return {0, 16};
    default:
        return {-4, 24};
    }
}

const SubChunk *BlockWorld::subChunkAt(int chunkX, int subChunkY, int chunkZ, bool &airIfMissing) const {
    airIfMissing = false;
    const auto column = columns_.find({chunkX, chunkZ});
    if (column == columns_.end()) {
        return nullptr;
    }
    const auto section = column->second.subChunks.find(subChunkY);
    if (section != column->second.subChunks.end()) {
        return &section->second;
    }
    const auto range = heightRange(dimension_);
    airIfMissing = column->second.complete || subChunkY < range.baseSubChunk ||
                   subChunkY >= range.baseSubChunk + range.subChunkCount;
    return nullptr;
}

void BlockWorld::startGame(const StartGamePacket &packet) {
    columns_.clear();
    ++revision_;
    palette_.configure(packet);
    dimension_ = packet.mDimensionId;
}

void BlockWorld::dimensionData(const DimensionDataPacket &packet) {
    for (const auto &definition : packet.mDefinitions) {
        if (definition.mMaximumHeight <= definition.mMinimumHeight) {
            continue;
        }
        for (const auto &[name, dimension] : kDimensionNames) {
            if (definition.mId != name) {
                continue;
            }
            const auto base = static_cast<int>(std::floor(definition.mMinimumHeight / 16.0));
            const auto top = static_cast<int>(std::ceil(definition.mMaximumHeight / 16.0));
            serverRanges_[dimension] = HeightRange{base, top - base};
        }
    }
}

void BlockWorld::levelChunk(const LevelChunkPacket &packet) {
    if (packet.mDimension != dimension_ || packet.mCachingEnabled || packet.mClientBiomeUpdate) {
        return;
    }
    const ColumnKey key{packet.mChunkX, packet.mChunkZ};
    const auto range = heightRange(dimension_);
    if (packet.mRequestSubChunks) {
        Column column;
        column.tail = packet.mData;
        column.requestLimit = packet.mSubChunkLimit;
        decodeBiomes(packet.mData, 0, range.baseSubChunk, range.subChunkCount, column.biomes);
        replaceColumn(key, std::move(column));
        return;
    }
    if (packet.mSubChunksLength > static_cast<uint32_t>(range.subChunkCount)) {
        eraseColumn(key);
        return;
    }
    Column column;
    column.complete = true;
    const auto *data = reinterpret_cast<const uint8_t *>(packet.mData.data());
    size_t offset = 0;
    for (uint32_t index = 0; index < packet.mSubChunksLength; ++index) {
        SubChunk section;
        std::optional<int> sectionY;
        size_t consumed = 0;
        if (!SubChunk::decode(data + offset, packet.mData.size() - offset, palette_, section, sectionY, consumed)) {
            eraseColumn(key);
            return;
        }
        const int y = sectionY.value_or(range.baseSubChunk + static_cast<int>(index));
        if (y < range.baseSubChunk || y >= range.baseSubChunk + range.subChunkCount) {
            eraseColumn(key);
            return;
        }
        column.subChunks[y] = std::move(section);
        offset += consumed;
    }
    column.tail = packet.mData.substr(offset);
    decodeBiomes(packet.mData, offset, range.baseSubChunk, range.subChunkCount, column.biomes);
    replaceColumn(key, std::move(column));
}

void BlockWorld::subChunk(const SubChunkPacket &packet) {
    if (packet.mCacheEnabled || packet.mDimension != dimension_) {
        return;
    }
    for (const auto &entry : packet.mSubChunks) {
        const int chunkX = packet.mCenterPosition.x + entry.mPosition.x;
        const int chunkY = packet.mCenterPosition.y + entry.mPosition.y;
        const int chunkZ = packet.mCenterPosition.z + entry.mPosition.z;
        if (entry.mResult == SubChunkRequestResult::SuccessAllAir ||
            (entry.mResult == SubChunkRequestResult::Success && !entry.mHasData)) {
            replaceSection(chunkX, chunkY, chunkZ, SubChunk{});
            continue;
        }
        if (entry.mResult != SubChunkRequestResult::Success) {
            continue;
        }
        SubChunk section;
        std::optional<int> sectionY;
        size_t consumed = 0;
        if (SubChunk::decode(reinterpret_cast<const uint8_t *>(entry.mData.data()), entry.mData.size(), palette_,
                             section, sectionY, consumed)) {
            replaceSection(chunkX, chunkY, chunkZ, std::move(section));
        } else {
            replaceSection(chunkX, chunkY, chunkZ, std::nullopt);
        }
    }
}

void BlockWorld::setBlock(int x, int y, int z, size_t layer, uint32_t networkId) {
    const auto column = columns_.find({chunkOf(x), chunkOf(z)});
    if (column == columns_.end()) {
        return;
    }
    auto section = column->second.subChunks.find(chunkOf(y));
    if (section == column->second.subChunks.end()) {
        if (!column->second.complete) {
            return;
        }
        section = column->second.subChunks.emplace(chunkOf(y), SubChunk{}).first;
    }
    if (section->second.networkId(layer, x, y, z) == networkId) return;
    section->second.set(layer, x, y, z, networkId);
    column->second.revision = ++revision_;
}

void BlockWorld::updateBlock(const UpdateBlockPacket &packet) {
    setBlock(packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z, packet.mDataLayer,
             packet.mRuntimeId);
}

void BlockWorld::updateSubChunkBlocks(const UpdateSubChunkBlocksPacket &packet) {
    for (const auto &entry : packet.mStandardBlocks) {
        setBlock(entry.mPosition.x, entry.mPosition.y, entry.mPosition.z, 0, entry.mRuntimeId);
    }
    for (const auto &entry : packet.mExtraBlocks) {
        setBlock(entry.mPosition.x, entry.mPosition.y, entry.mPosition.z, 1, entry.mRuntimeId);
    }
}

void BlockWorld::publisherUpdate(const NetworkChunkPublisherUpdatePacket &packet) {
    const int centerX = chunkOf(packet.mPosition.x);
    const int centerZ = chunkOf(packet.mPosition.z);
    const auto radius = static_cast<int>(packet.mRadius >> 4);
    if (radius <= 0) {
        return;
    }
    for (auto column = columns_.begin(); column != columns_.end();) {
        if (chunkInView(radius, column->first.first, column->first.second, centerX, centerZ)) {
            ++column;
        } else {
            column = columns_.erase(column);
            ++revision_;
        }
    }
}

void BlockWorld::changeDimension(const ChangeDimensionPacket &packet) {
    columns_.clear();
    ++revision_;
    dimension_ = packet.mDimension;
}

}
