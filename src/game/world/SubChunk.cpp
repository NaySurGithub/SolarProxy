#include "solar/game/world/SubChunk.h"

#include "Core/NBT/NbtIo.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"

#include <algorithm>
#include <array>
#include <exception>
#include <string>

namespace solar {
namespace {

constexpr std::array<uint8_t, 9> kSupportedBits{0, 1, 2, 3, 4, 5, 6, 8, 16};

size_t wordCount(uint8_t bits) {
    if (bits == 0) {
        return 0;
    }
    const size_t perWord = 32 / bits;
    return (kBlocksPerSubChunk + perWord - 1) / perWord;
}

uint8_t bitsForPaletteSize(size_t size) {
    for (const uint8_t bits : kSupportedBits) {
        if (bits == 16 || size <= (size_t(1) << bits)) {
            return bits;
        }
    }
    return 16;
}

class Reader {
public:
    Reader(const uint8_t *data, size_t size) : data_(data), size_(size) {
    }

    size_t position() const {
        return offset_;
    }

    bool byte(uint8_t &out) {
        if (offset_ >= size_) {
            return false;
        }
        out = data_[offset_++];
        return true;
    }

    bool words(std::vector<uint32_t> &out) {
        if (size_ - offset_ < out.size() * 4) {
            return false;
        }
        for (auto &word : out) {
            const uint8_t *bytes = data_ + offset_;
            word = uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) |
                   (uint32_t(bytes[3]) << 24);
            offset_ += 4;
        }
        return true;
    }

    bool varInt(int32_t &out) {
        uint32_t encoded = 0;
        for (int index = 0; index < 5; ++index) {
            uint8_t value = 0;
            if (!byte(value) || (index == 4 && (value & 0xF0) != 0)) {
                return false;
            }
            encoded |= uint32_t(value & 0x7F) << (index * 7);
            if ((value & 0x80) == 0) {
                const auto magnitude = static_cast<int32_t>(encoded >> 1);
                out = (encoded & 1) != 0 ? ~magnitude : magnitude;
                return true;
            }
        }
        return false;
    }

    bool networkTag(Tag &out) {
        if (offset_ >= size_) {
            return false;
        }
        try {
            ReadOnlyBinaryStream stream(std::string(reinterpret_cast<const char *>(data_ + offset_), size_ - offset_));
            out = NbtIo::readTag(stream, NbtVariant::Network);
            offset_ += stream.getOffset();
            return out.getType() == Tag::Type::Compound;
        } catch (const std::exception &) {
            return false;
        }
    }

private:
    const uint8_t *data_;
    size_t size_;
    size_t offset_ = 0;
};

bool decodeStorage(Reader &reader, const BlockPalette &palette, PalettedStorage &out) {
    uint8_t header = 0;
    if (!reader.byte(header)) {
        return false;
    }
    const bool persistent = (header & 1) == 0;
    const auto bits = static_cast<uint8_t>(header >> 1);
    if (std::find(kSupportedBits.begin(), kSupportedBits.end(), bits) == kSupportedBits.end()) {
        return false;
    }
    std::vector<uint32_t> words(wordCount(bits));
    if (!reader.words(words)) {
        return false;
    }
    size_t paletteSize = 1;
    if (bits != 0) {
        int32_t count = 0;
        if (!reader.varInt(count)) {
            return false;
        }
        const size_t maximum = std::min(size_t(1) << bits, kBlocksPerSubChunk);
        if (persistent && (count <= 0 || size_t(count) > maximum)) {
            return false;
        }
        paletteSize = std::clamp(size_t(std::max(count, int32_t(1))), size_t(1), maximum);
    }
    std::vector<uint32_t> values(paletteSize);
    for (auto &value : values) {
        if (persistent) {
            Tag state;
            if (!reader.networkTag(state)) {
                return false;
            }
            const auto networkId = palette.networkId(state);
            if (!networkId) {
                return false;
            }
            value = *networkId;
            continue;
        }
        int32_t networkId = 0;
        if (!reader.varInt(networkId)) {
            return false;
        }
        value = static_cast<uint32_t>(networkId);
    }
    out = PalettedStorage(bits, std::move(words), std::move(values));
    return true;
}

void writeVarInt(std::string &out, int32_t value) {
    auto encoded = (static_cast<uint32_t>(value) << 1) ^ static_cast<uint32_t>(value >> 31);
    while (encoded >= 0x80) {
        out.push_back(static_cast<char>((encoded & 0x7F) | 0x80));
        encoded >>= 7;
    }
    out.push_back(static_cast<char>(encoded));
}

void writeWord(std::string &out, uint32_t word) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((word >> shift) & 0xFF));
    }
}

}

void PalettedStorage::encode(std::string &out, uint32_t airId, const NetworkIdMapper &map) const {
    out.push_back(static_cast<char>((bits_ << 1) | 1));
    for (const auto word : words_) {
        writeWord(out, word);
    }
    if (bits_ != 0) {
        writeVarInt(out, static_cast<int32_t>(values_.size()));
    }
    for (const auto value : values_) {
        const auto real = value == kImplicitAir ? airId : value;
        writeVarInt(out, static_cast<int32_t>(map ? map(real) : real));
    }
}

std::string SubChunk::encode(int index, uint32_t airId, const NetworkIdMapper &map) const {
    std::string out;
    out.push_back(static_cast<char>(9));
    const size_t count = std::max<size_t>(layers_.size(), 1);
    out.push_back(static_cast<char>(count));
    out.push_back(static_cast<char>(static_cast<int8_t>(index)));
    if (layers_.empty()) {
        PalettedStorage::uniform(kImplicitAir).encode(out, airId, map);
        return out;
    }
    for (size_t layer = 0; layer < layers_.size(); ++layer) {
        layers_[layer].encode(out, airId, layer == 0 ? map : NetworkIdMapper{});
    }
    return out;
}

bool PalettedStorage::equivalent(const PalettedStorage &other) const {
    if (bits_ == other.bits_ && words_ == other.words_ && values_ == other.values_) return true;
    for (size_t index = 0; index < kBlocksPerSubChunk; ++index) {
        if (at(index) != other.at(index)) return false;
    }
    return true;
}

bool SubChunk::equivalent(const SubChunk &other) const {
    const PalettedStorage air;
    for (size_t index = 0; index < 2; ++index) {
        const auto a = layer(index);
        const auto b = other.layer(index);
        if (!(a ? *a : air).equivalent(b ? *b : air)) return false;
    }
    return true;
}

size_t blockIndex(int x, int y, int z) {
    return (size_t(x & 15) << 8) | (size_t(z & 15) << 4) | size_t(y & 15);
}

PalettedStorage::PalettedStorage(uint8_t bits, std::vector<uint32_t> words, std::vector<uint32_t> values)
    : bits_(bits), words_(std::move(words)), values_(std::move(values)) {
    if (values_.empty()) {
        values_.push_back(kImplicitAir);
    }
}

PalettedStorage PalettedStorage::uniform(uint32_t networkId) {
    return PalettedStorage(0, {}, {networkId});
}

size_t PalettedStorage::paletteIndex(size_t index) const {
    if (bits_ == 0) {
        return 0;
    }
    const size_t perWord = 32 / bits_;
    const uint32_t word = words_[index / perWord];
    const auto shift = static_cast<uint32_t>((index % perWord) * bits_);
    return (word >> shift) & ((1u << bits_) - 1u);
}

uint32_t PalettedStorage::at(size_t index) const {
    const size_t entry = paletteIndex(index);
    return entry < values_.size() ? values_[entry] : values_.front();
}

const std::vector<uint32_t> &PalettedStorage::palette() const {
    return values_;
}

void PalettedStorage::writeIndex(size_t index, uint32_t entry) {
    if (bits_ == 0) {
        return;
    }
    const size_t perWord = 32 / bits_;
    uint32_t &word = words_[index / perWord];
    const auto shift = static_cast<uint32_t>((index % perWord) * bits_);
    const uint32_t mask = ((1u << bits_) - 1u) << shift;
    word = (word & ~mask) | ((entry << shift) & mask);
}

void PalettedStorage::repack(uint8_t bits) {
    std::vector<uint32_t> entries(kBlocksPerSubChunk);
    for (size_t index = 0; index < kBlocksPerSubChunk; ++index) {
        entries[index] = static_cast<uint32_t>(std::min(paletteIndex(index), values_.size() - 1));
    }
    bits_ = bits;
    words_.assign(wordCount(bits), 0);
    for (size_t index = 0; index < kBlocksPerSubChunk; ++index) {
        writeIndex(index, entries[index]);
    }
}

void PalettedStorage::set(size_t index, uint32_t networkId) {
    if (index >= kBlocksPerSubChunk || at(index) == networkId) {
        return;
    }
    auto found = std::find(values_.begin(), values_.end(), networkId);
    const auto entry = static_cast<uint32_t>(found - values_.begin());
    if (found == values_.end()) {
        values_.push_back(networkId);
    }
    const uint8_t needed = bitsForPaletteSize(values_.size());
    if (needed > bits_) {
        repack(needed);
    }
    writeIndex(index, entry);
}

bool PalettedStorage::containsOnly(uint32_t networkId) const {
    if (bits_ == 0) {
        return values_.front() == networkId;
    }
    for (size_t index = 0; index < kBlocksPerSubChunk; ++index) {
        if (at(index) != networkId) {
            return false;
        }
    }
    return true;
}

bool SubChunk::decode(const uint8_t *data, size_t size, const BlockPalette &palette, SubChunk &out,
                      std::optional<int> &index, size_t &consumed) {
    Reader reader(data, size);
    uint8_t version = 0;
    if (!reader.byte(version)) {
        return false;
    }
    size_t storageCount = 1;
    index.reset();
    if (version == 8 || version == 9) {
        uint8_t count = 0;
        if (!reader.byte(count)) {
            return false;
        }
        storageCount = count;
        if (version == 9) {
            uint8_t y = 0;
            if (!reader.byte(y)) {
                return false;
            }
            index = static_cast<int8_t>(y);
        }
    } else if (version != 1) {
        return false;
    }
    if (storageCount > kMaxStorageLayers) {
        return false;
    }
    SubChunk subChunk;
    subChunk.layers_.resize(storageCount);
    for (auto &storage : subChunk.layers_) {
        if (!decodeStorage(reader, palette, storage)) {
            return false;
        }
    }
    consumed = reader.position();
    out = std::move(subChunk);
    return true;
}

uint32_t SubChunk::networkId(size_t layer, int x, int y, int z) const {
    if (layer >= layers_.size()) {
        return kImplicitAir;
    }
    return layers_[layer].at(blockIndex(x, y, z));
}

const PalettedStorage *SubChunk::layer(size_t index) const {
    return index < layers_.size() ? &layers_[index] : nullptr;
}

void SubChunk::set(size_t layer, int x, int y, int z, uint32_t networkId) {
    if (layer >= kMaxStorageLayers) {
        return;
    }
    if (layer >= layers_.size()) {
        if (networkId == kImplicitAir) {
            return;
        }
        while (layers_.size() <= layer) {
            layers_.push_back(PalettedStorage::uniform(kImplicitAir));
        }
    }
    layers_[layer].set(blockIndex(x, y, z), networkId);
    while (!layers_.empty() && layers_.back().containsOnly(kImplicitAir)) {
        layers_.pop_back();
    }
}

}
