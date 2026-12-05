#pragma once

#include "solar/game/world/BlockPalette.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace solar {

inline constexpr size_t kBlocksPerSubChunk = 16 * 16 * 16;
inline constexpr size_t kMaxStorageLayers = 16;

using NetworkIdMapper = std::function<uint32_t(uint32_t networkId)>;

class PalettedStorage {
public:
    PalettedStorage() = default;
    PalettedStorage(uint8_t bits, std::vector<uint32_t> words, std::vector<uint32_t> values);

    static PalettedStorage uniform(uint32_t networkId);

    uint32_t at(size_t index) const;
    const std::vector<uint32_t> &palette() const;
    void set(size_t index, uint32_t networkId);
    bool containsOnly(uint32_t networkId) const;
    bool equivalent(const PalettedStorage &other) const;
    void encode(std::string &out, uint32_t airId, const NetworkIdMapper &map) const;

private:
    size_t paletteIndex(size_t index) const;
    void writeIndex(size_t index, uint32_t paletteIndex);
    void repack(uint8_t bits);

    uint8_t bits_ = 0;
    std::vector<uint32_t> words_;
    std::vector<uint32_t> values_{kImplicitAir};
};

class SubChunk {
public:
    static bool decode(const uint8_t *data, size_t size, const BlockPalette &palette, SubChunk &out,
                       std::optional<int> &index, size_t &consumed);

    uint32_t networkId(size_t layer, int x, int y, int z) const;
    const PalettedStorage *layer(size_t index) const;
    bool equivalent(const SubChunk &other) const;
    void set(size_t layer, int x, int y, int z, uint32_t networkId);
    std::string encode(int index, uint32_t airId, const NetworkIdMapper &map) const;

private:
    std::vector<PalettedStorage> layers_;
};

size_t blockIndex(int x, int y, int z);

}
