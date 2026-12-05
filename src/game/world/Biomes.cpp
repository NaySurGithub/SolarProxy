#include "solar/game/world/Biomes.h"

#include <unordered_map>

namespace solar {
namespace {

constexpr uint8_t kReusedSection = 0x7f;
constexpr uint8_t kMaxBits = 32;
constexpr size_t kValues = 4096;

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

uint32_t readWord(const std::string &data, size_t offset) {
    return static_cast<uint32_t>(static_cast<uint8_t>(data[offset])) |
           static_cast<uint32_t>(static_cast<uint8_t>(data[offset + 1])) << 8 |
           static_cast<uint32_t>(static_cast<uint8_t>(data[offset + 2])) << 16 |
           static_cast<uint32_t>(static_cast<uint8_t>(data[offset + 3])) << 24;
}

const std::unordered_map<uint32_t, const char *> &names() {
    static const std::unordered_map<uint32_t, const char *> kNames = {
        {0, "Ocean"}, {1, "Plains"}, {2, "Desert"}, {3, "Windswept Hills"}, {4, "Forest"}, {5, "Taiga"},
        {6, "Swamp"}, {7, "River"}, {8, "Nether Wastes"}, {9, "The End"}, {10, "Frozen Ocean"},
        {11, "Frozen River"}, {12, "Snowy Plains"}, {13, "Snowy Mountains"}, {14, "Mushroom Fields"},
        {15, "Mushroom Shore"}, {16, "Beach"}, {17, "Desert Hills"}, {18, "Wooded Hills"}, {19, "Taiga Hills"},
        {20, "Mountain Edge"}, {21, "Jungle"}, {22, "Jungle Hills"}, {23, "Sparse Jungle"}, {24, "Deep Ocean"},
        {25, "Stony Shore"}, {26, "Snowy Beach"}, {27, "Birch Forest"}, {28, "Birch Forest Hills"},
        {29, "Dark Forest"}, {30, "Snowy Taiga"}, {31, "Snowy Taiga Hills"}, {32, "Old Growth Pine Taiga"},
        {33, "Giant Tree Taiga Hills"}, {34, "Windswept Forest"}, {35, "Savanna"}, {36, "Savanna Plateau"},
        {37, "Badlands"}, {38, "Wooded Badlands"}, {39, "Badlands Plateau"}, {40, "Warm Ocean"},
        {41, "Deep Warm Ocean"}, {42, "Lukewarm Ocean"}, {43, "Deep Lukewarm Ocean"}, {44, "Cold Ocean"},
        {45, "Deep Cold Ocean"}, {46, "Frozen Ocean"}, {47, "Deep Frozen Ocean"}, {48, "Bamboo Jungle"},
        {49, "Bamboo Jungle Hills"}, {129, "Sunflower Plains"}, {130, "Desert Lakes"},
        {131, "Windswept Gravelly Hills"}, {132, "Flower Forest"}, {133, "Taiga Mountains"},
        {134, "Swamp Hills"}, {140, "Ice Spikes"}, {149, "Modified Jungle"}, {151, "Modified Jungle Edge"},
        {155, "Old Growth Birch Forest"}, {156, "Tall Birch Hills"}, {157, "Dark Forest Hills"},
        {158, "Snowy Taiga Mountains"}, {160, "Old Growth Spruce Taiga"}, {161, "Giant Spruce Taiga Hills"},
        {162, "Windswept Forest"}, {163, "Windswept Savanna"}, {164, "Shattered Savanna Plateau"},
        {165, "Eroded Badlands"}, {166, "Modified Wooded Badlands"}, {167, "Modified Badlands Plateau"},
        {178, "Soul Sand Valley"}, {179, "Crimson Forest"}, {180, "Warped Forest"}, {181, "Basalt Deltas"},
        {182, "Jagged Peaks"}, {183, "Frozen Peaks"}, {184, "Snowy Slopes"}, {185, "Grove"}, {186, "Meadow"},
        {187, "Lush Caves"}, {188, "Dripstone Caves"}, {189, "Stony Peaks"}, {190, "Deep Dark"},
        {191, "Mangrove Swamp"}, {192, "Cherry Grove"}, {193, "Pale Garden"},
    };
    return kNames;
}

}

uint32_t BiomeStorage::at(size_t index) const {
    if (bits_ == 0 || words_.empty()) {
        return palette_.front();
    }
    const size_t perWord = 32 / bits_;
    const size_t word = index / perWord;
    if (word >= words_.size()) {
        return palette_.front();
    }
    const uint32_t mask = bits_ == 32 ? 0xFFFFFFFFu : (1u << bits_) - 1;
    const uint32_t entry = (words_[word] >> ((index % perWord) * bits_)) & mask;
    return entry < palette_.size() ? palette_[entry] : palette_.front();
}

bool decodeBiomes(const std::string &data, size_t offset, int baseSubChunk, int sections,
                  std::map<int, BiomeStorage> &out) {
    const BiomeStorage *previous = nullptr;
    for (int section = 0; section < sections; ++section) {
        if (offset >= data.size()) {
            return false;
        }
        const auto bits = static_cast<uint8_t>(static_cast<uint8_t>(data[offset++]) >> 1);
        const int y = baseSubChunk + section;
        if (bits == kReusedSection) {
            if (previous == nullptr) {
                return false;
            }
            out[y] = *previous;
            previous = &out[y];
            continue;
        }
        if (bits > kMaxBits) {
            return false;
        }
        BiomeStorage storage;
        storage.bits_ = bits;
        int32_t entries = 1;
        if (bits != 0) {
            const size_t perWord = 32 / bits;
            const size_t words = (kValues + perWord - 1) / perWord;
            if (data.size() - offset < words * 4) {
                return false;
            }
            storage.words_.resize(words);
            for (size_t word = 0; word < words; ++word, offset += 4) {
                storage.words_[word] = readWord(data, offset);
            }
            if (!readVarInt(data, offset, entries) || entries <= 0 || entries > static_cast<int32_t>(kValues)) {
                return false;
            }
        }
        storage.palette_.clear();
        for (int32_t entry = 0; entry < entries; ++entry) {
            int32_t value = 0;
            if (!readVarInt(data, offset, value)) {
                return false;
            }
            storage.palette_.push_back(static_cast<uint32_t>(value));
        }
        out[y] = std::move(storage);
        previous = &out[y];
    }
    return true;
}

std::string biomeName(uint32_t id) {
    const auto found = names().find(id);
    return found != names().end() ? found->second : "Biome " + std::to_string(id);
}

}
