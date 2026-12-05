#include "solar/game/schematic/BlockUpgrader.h"
#include "solar/game/schematic/JavaBlocks.h"
#include "solar/game/schematic/Schematic.h"

#include "solar/core/Compression.h"
#include "solar/core/Hash.h"

#include "Core/NBT/NbtIo.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

constexpr size_t kMaximumFileSize = size_t{64} << 20;
constexpr int64_t kMaximumVolume = int64_t{1} << 27;
constexpr size_t kMaximumListSize = size_t{1} << 28;
const std::string kLegacyGrass = "minecraft:grass";
const std::string kShortGrass = "minecraft:short_grass";

std::optional<int64_t> integerValue(const Tag *tag) {
    if (tag == nullptr) {
        return std::nullopt;
    }
    switch (tag->getType()) {
    case Tag::Type::Byte:
        return static_cast<int64_t>(tag->asByte());
    case Tag::Type::Short:
        return static_cast<int64_t>(tag->asShort());
    case Tag::Type::Int:
        return static_cast<int64_t>(tag->asInt());
    case Tag::Type::Long:
        return tag->asLong();
    default:
        return std::nullopt;
    }
}

std::optional<std::vector<int64_t>> integerArray(const Tag *tag) {
    if (tag == nullptr) {
        return std::nullopt;
    }
    std::vector<int64_t> values;
    switch (tag->getType()) {
    case Tag::Type::ByteArray:
        for (const auto value : tag->asByteArray()) {
            values.push_back(value);
        }
        return values;
    case Tag::Type::IntArray:
        for (const auto value : tag->asIntArray()) {
            values.push_back(value);
        }
        return values;
    case Tag::Type::LongArray:
        return tag->asLongArray();
    case Tag::Type::List:
        for (const auto &entry : tag->getList()) {
            const auto value = integerValue(&entry);
            if (!value) {
                return std::nullopt;
            }
            values.push_back(*value);
        }
        return values;
    default:
        return std::nullopt;
    }
}

std::optional<std::vector<uint8_t>> byteArray(const Tag *tag) {
    const auto values = integerArray(tag);
    if (!values) {
        return std::nullopt;
    }
    std::vector<uint8_t> bytes;
    bytes.reserve(values->size());
    for (const auto value : *values) {
        bytes.push_back(static_cast<uint8_t>(value));
    }
    return bytes;
}

void checkVolume(const SchematicVec &size) {
    if (size[0] <= 0 || size[1] <= 0 || size[2] <= 0) {
        throw std::runtime_error("decode schematic: invalid size [" + std::to_string(size[0]) + " " +
                                 std::to_string(size[1]) + " " + std::to_string(size[2]) + "]");
    }
    if (static_cast<int64_t>(size[0]) * size[1] * size[2] > kMaximumVolume) {
        throw std::runtime_error("decode schematic: volume exceeds " + std::to_string(kMaximumVolume));
    }
}

SchematicBlock blockOf(const VersionedBlockState &state) {
    SchematicBlock block;
    block.name = state.name;
    block.states = state.states;
    block.version = state.version;
    return block;
}

SchematicBlock upgradeState(std::string name, Tag states, int32_t version, bool legacyGrass) {
    if (legacyGrass && name == kLegacyGrass) {
        name = kShortGrass;
    }
    VersionedBlockState state{name, states, version};
    if (const auto resolved = resolveBedrockState(state)) {
        return blockOf(*resolved);
    }
    return blockOf(state);
}

std::string payloadOf(const std::string &data) {
    if (!gzipCompressed(data) && !zlibCompressed(data)) {
        return data;
    }
    auto payload = inflateStream(data.data(), data.size(), kMaximumFileSize);
    if (!payload) {
        throw std::runtime_error("decompress schematic: invalid or oversized payload");
    }
    return *payload;
}

std::optional<Tag> readRoot(const std::string &payload, NbtVariant variant, std::string &error) {
    try {
        ReadOnlyBinaryStream stream(payload);
        EncodingSettings settings;
        settings.mMaxListSize = kMaximumListSize;
        settings.mMaxByteArraySize = kMaximumFileSize;
        stream.setEncodingSettings(settings);
        Tag root = NbtIo::readTag(stream, variant);
        if (!root.isCompound()) {
            error = "root is not a compound";
            return std::nullopt;
        }
        return root;
    } catch (const std::exception &exception) {
        error = exception.what();
        return std::nullopt;
    }
}

std::shared_ptr<SchematicModel> decodeStructure(const Tag &root, bool legacyGrass) {
    const auto size = integerArray(root.get("size"));
    if (!size || size->size() != 3) {
        throw std::runtime_error("decode schematic: mcstructure size must have three values");
    }
    const SchematicVec dimensions{static_cast<int32_t>((*size)[0]), static_cast<int32_t>((*size)[1]),
                                  static_cast<int32_t>((*size)[2])};
    checkVolume(dimensions);
    const Tag *structure = root.get("structure");
    if (structure == nullptr || !structure->isCompound()) {
        throw std::runtime_error("decode schematic: mcstructure has no structure compound");
    }
    const Tag *layers = structure->get("block_indices");
    if (layers == nullptr || !layers->isList() || layers->getList().empty()) {
        throw std::runtime_error("decode schematic: mcstructure has no block_indices");
    }
    const auto indices = integerArray(&layers->getList().front());
    if (!indices) {
        throw std::runtime_error("decode schematic: mcstructure block_indices are malformed");
    }
    const Tag *palettes = structure->get("palette");
    if (palettes == nullptr || !palettes->isCompound()) {
        throw std::runtime_error("decode schematic: mcstructure has no palette compound");
    }
    const Tag *defaults = palettes->get("default");
    if (defaults == nullptr || !defaults->isCompound()) {
        throw std::runtime_error("decode schematic: mcstructure has no default palette");
    }
    const Tag *entries = defaults->get("block_palette");
    if (entries == nullptr || !entries->isList() || entries->getList().empty()) {
        throw std::runtime_error("decode schematic: mcstructure block palette is empty");
    }
    std::vector<SchematicBlock> palette;
    for (size_t index = 0; index < entries->getList().size(); ++index) {
        const auto &entry = entries->getList()[index];
        if (!entry.isCompound()) {
            throw std::runtime_error("decode schematic: palette entry " + std::to_string(index) +
                                     " is not a compound");
        }
        const auto name = entry.getString("name");
        if (name.empty()) {
            throw std::runtime_error("decode schematic: palette entry " + std::to_string(index) + " has no name");
        }
        const Tag *states = entry.get("states");
        palette.push_back(upgradeState(name, states != nullptr && states->isCompound() ? *states : Tag::ofCompound(),
                                       entry.getInt("version"), legacyGrass));
    }
    auto model = std::make_shared<SchematicModel>(dimensions);
    const int32_t yz = dimensions[1] * dimensions[2];
    for (size_t index = 0; index < indices->size(); ++index) {
        const auto entry = (*indices)[index];
        if (entry < 0) {
            continue;
        }
        if (static_cast<size_t>(entry) >= palette.size()) {
            throw std::runtime_error("decode schematic: palette index " + std::to_string(entry) +
                                     " is out of range");
        }
        auto block = palette[static_cast<size_t>(entry)];
        const auto position = static_cast<int32_t>(index);
        block.position = {position / yz, position / dimensions[2] % dimensions[1], position % dimensions[2]};
        model->addBlock(std::move(block));
    }
    return model;
}

SchematicVec javaDimensions(const Tag &root) {
    SchematicVec size{};
    const char *keys[3] = {"Width", "Height", "Length"};
    for (int axis = 0; axis < 3; ++axis) {
        const auto value = integerValue(root.get(keys[axis]));
        if (!value) {
            throw std::runtime_error(std::string("decode schematic: missing ") + keys[axis]);
        }
        size[axis] = static_cast<int32_t>(static_cast<uint16_t>(*value));
    }
    checkVolume(size);
    return size;
}

SchematicVec javaIndexPosition(int64_t index, const SchematicVec &size) {
    const int64_t width = size[0];
    const int64_t length = size[2];
    return {static_cast<int32_t>(index % width), static_cast<int32_t>(index / (width * length)),
            static_cast<int32_t>(index / width % length)};
}

SchematicBlock javaBlock(const std::string &state) {
    return blockOf(resolveJavaState(parseJavaState(state)));
}

std::optional<uint64_t> readUvarint(const std::vector<uint8_t> &data, size_t &offset) {
    uint64_t value = 0;
    int shift = 0;
    while (offset < data.size()) {
        const uint8_t byte = data[offset++];
        if (shift == 63 && byte > 1) {
            return std::nullopt;
        }
        value |= static_cast<uint64_t>(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) {
            return value;
        }
        shift += 7;
        if (shift > 63) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::shared_ptr<SchematicModel> decodeSponge(const Tag &root) {
    const auto version = integerValue(root.get("Version")).value_or(0);
    if (version < 1 || version > 3) {
        throw std::runtime_error("decode schematic: unsupported Sponge version " + std::to_string(version));
    }
    const auto size = javaDimensions(root);
    const Tag *container = &root;
    std::string dataKey = "BlockData";
    if (version == 3) {
        container = root.get("Blocks");
        if (container == nullptr || !container->isCompound()) {
            throw std::runtime_error("decode schematic: Sponge v3 file has no Blocks");
        }
        dataKey = "Data";
    }
    const Tag *rawPalette = container->get("Palette");
    if (rawPalette == nullptr || !rawPalette->isCompound() || rawPalette->size() == 0) {
        throw std::runtime_error("decode schematic: Sponge palette is missing");
    }
    std::map<int64_t, SchematicBlock> palette;
    const auto &keys = rawPalette->getKeys();
    const auto &values = rawPalette->getValues();
    for (size_t index = 0; index < keys.size(); ++index) {
        const auto value = integerValue(&values[index]);
        if (!value || *value < 0) {
            throw std::runtime_error("decode schematic: invalid Sponge palette index");
        }
        if (palette.count(*value) != 0) {
            throw std::runtime_error("decode schematic: duplicate Sponge palette index " + std::to_string(*value));
        }
        palette.emplace(*value, javaBlock(keys[index]));
    }
    const auto data = byteArray(container->get(dataKey));
    if (!data) {
        throw std::runtime_error("decode schematic: Sponge " + dataKey + " is missing");
    }
    auto model = std::make_shared<SchematicModel>(size);
    const int64_t volume = static_cast<int64_t>(size[0]) * size[1] * size[2];
    size_t offset = 0;
    for (int64_t index = 0; index < volume; ++index) {
        const auto value = readUvarint(*data, offset);
        if (!value || *value > 0x7fffffff) {
            throw std::runtime_error("decode schematic: invalid Sponge block data at block " + std::to_string(index));
        }
        const auto found = palette.find(static_cast<int64_t>(*value));
        if (found == palette.end()) {
            throw std::runtime_error("missing Sponge palette index " + std::to_string(*value) + " at block " +
                                     std::to_string(index));
        }
        auto block = found->second;
        block.position = javaIndexPosition(index, size);
        model->addBlock(std::move(block));
    }
    if (offset != data->size()) {
        throw std::runtime_error("decode schematic: " + std::to_string(data->size() - offset) +
                                 " trailing Sponge data bytes");
    }
    return model;
}

std::shared_ptr<SchematicModel> decodeLegacy(const Tag &root) {
    const auto size = javaDimensions(root);
    const auto blocks = byteArray(root.get("Blocks"));
    if (!blocks) {
        throw std::runtime_error("decode schematic: legacy file has no Blocks");
    }
    const auto metadata = byteArray(root.get("Data"));
    if (!metadata) {
        throw std::runtime_error("decode schematic: legacy file has no Data");
    }
    const auto additions = byteArray(root.get("AddBlocks")).value_or(std::vector<uint8_t>{});
    const int64_t volume = static_cast<int64_t>(size[0]) * size[1] * size[2];
    if (static_cast<int64_t>(blocks->size()) < volume || static_cast<int64_t>(metadata->size()) < volume) {
        throw std::runtime_error("decode schematic: legacy block arrays are shorter than the volume");
    }
    std::unordered_map<uint32_t, SchematicBlock> cache;
    auto model = std::make_shared<SchematicModel>(size);
    for (int64_t index = 0; index < volume; ++index) {
        uint16_t id = (*blocks)[static_cast<size_t>(index)];
        const int64_t half = index >> 1;
        if (half < static_cast<int64_t>(additions.size())) {
            uint8_t nibble = additions[static_cast<size_t>(half)];
            if ((index & 1) == 0) {
                nibble >>= 4;
            }
            id |= static_cast<uint16_t>((nibble & 0x0f) << 8);
        }
        const uint8_t meta = (*metadata)[static_cast<size_t>(index)] & 0x0f;
        const uint32_t key = (static_cast<uint32_t>(id) << 8) | meta;
        auto found = cache.find(key);
        if (found == cache.end()) {
            found = cache.emplace(key, blockOf(resolveLegacyJavaBlock(id, meta))).first;
        }
        auto block = found->second;
        block.position = javaIndexPosition(index, size);
        model->addBlock(std::move(block));
    }
    return model;
}

struct LitematicRegion {
    SchematicVec origin{};
    SchematicVec size{};
    std::vector<SchematicBlock> palette;
    std::vector<int64_t> states;

    int paletteIndex(int64_t index, int bitsPerEntry) const {
        const int64_t start = index * bitsPerEntry;
        const int64_t word = start >> 6;
        const unsigned offset = static_cast<unsigned>(start & 63);
        if (word >= static_cast<int64_t>(states.size())) {
            return -1;
        }
        const uint64_t mask = (uint64_t{1} << static_cast<unsigned>(bitsPerEntry)) - 1;
        uint64_t value = static_cast<uint64_t>(states[static_cast<size_t>(word)]) >> offset;
        if (static_cast<int>(offset) + bitsPerEntry > 64 && word + 1 < static_cast<int64_t>(states.size())) {
            value |= static_cast<uint64_t>(states[static_cast<size_t>(word + 1)]) << (64 - offset);
        }
        return static_cast<int>(value & mask);
    }
};

SchematicVec litematicVector(const Tag *tag) {
    if (tag == nullptr || !tag->isCompound()) {
        throw std::runtime_error("region vector is missing");
    }
    SchematicVec out{};
    const char *keys[3] = {"x", "y", "z"};
    for (int axis = 0; axis < 3; ++axis) {
        const auto value = integerValue(tag->get(keys[axis]));
        if (!value) {
            throw std::runtime_error(std::string("region vector ") + keys[axis] + " must be an integer");
        }
        out[axis] = static_cast<int32_t>(*value);
    }
    return out;
}

LitematicRegion readLitematicRegion(const Tag &compound) {
    const auto position = litematicVector(compound.get("Position"));
    const auto rawSize = litematicVector(compound.get("Size"));
    LitematicRegion region;
    for (int axis = 0; axis < 3; ++axis) {
        int32_t length = rawSize[axis];
        int32_t origin = position[axis];
        if (length < 0) {
            length = -length;
            origin = position[axis] - length + 1;
        }
        region.size[axis] = length;
        region.origin[axis] = origin;
    }
    try {
        checkVolume(region.size);
    } catch (const std::exception &) {
        throw std::runtime_error("litematica region volume exceeds " + std::to_string(kMaximumVolume));
    }
    const Tag *entries = compound.get("BlockStatePalette");
    if (entries == nullptr || !entries->isList() || entries->getList().empty()) {
        throw std::runtime_error("region has no block palette");
    }
    for (size_t index = 0; index < entries->getList().size(); ++index) {
        const auto &entry = entries->getList()[index];
        if (!entry.isCompound()) {
            throw std::runtime_error("palette entry " + std::to_string(index) + " is not a compound");
        }
        const auto name = entry.getString("Name");
        if (name.empty()) {
            throw std::runtime_error("palette entry " + std::to_string(index) + " has no name");
        }
        JavaBlockState state{name, {}};
        if (const Tag *properties = entry.get("Properties"); properties != nullptr && properties->isCompound()) {
            const auto &keys = properties->getKeys();
            const auto &values = properties->getValues();
            for (size_t property = 0; property < keys.size(); ++property) {
                if (values[property].getType() == Tag::Type::String) {
                    state.properties[keys[property]] = values[property].asString();
                }
            }
        }
        region.palette.push_back(blockOf(resolveJavaState(state)));
    }
    const auto states = integerArray(compound.get("BlockStates"));
    if (!states) {
        throw std::runtime_error("region has no block states");
    }
    region.states = *states;
    return region;
}

int bitLength(unsigned value) {
    int bits = 0;
    while (value != 0) {
        ++bits;
        value >>= 1;
    }
    return bits;
}

std::shared_ptr<SchematicModel> decodeLitematic(const Tag &root) {
    const Tag *regions = root.get("Regions");
    if (regions == nullptr || !regions->isCompound() || regions->size() == 0) {
        throw std::runtime_error("litematica has no regions");
    }
    std::vector<LitematicRegion> parsed;
    SchematicVec lowest{1 << 30, 1 << 30, 1 << 30};
    SchematicVec highest{-(1 << 30), -(1 << 30), -(1 << 30)};
    const auto &names = regions->getKeys();
    const auto &values = regions->getValues();
    for (size_t index = 0; index < names.size(); ++index) {
        if (!values[index].isCompound()) {
            throw std::runtime_error("litematica region \"" + names[index] + "\" is not a compound");
        }
        LitematicRegion region;
        try {
            region = readLitematicRegion(values[index]);
        } catch (const std::exception &error) {
            throw std::runtime_error("litematica region \"" + names[index] + "\": " + error.what());
        }
        for (int axis = 0; axis < 3; ++axis) {
            lowest[axis] = std::min(lowest[axis], region.origin[axis]);
            highest[axis] = std::max(highest[axis], region.origin[axis] + region.size[axis] - 1);
        }
        parsed.push_back(std::move(region));
    }
    const SchematicVec size{highest[0] - lowest[0] + 1, highest[1] - lowest[1] + 1, highest[2] - lowest[2] + 1};
    checkVolume(size);
    auto model = std::make_shared<SchematicModel>(size);
    for (const auto &region : parsed) {
        const int bitsPerEntry = std::max(2, bitLength(static_cast<unsigned>(region.palette.size() - 1)));
        const int64_t volume = static_cast<int64_t>(region.size[0]) * region.size[1] * region.size[2];
        for (int64_t index = 0; index < volume; ++index) {
            const int entry = region.paletteIndex(index, bitsPerEntry);
            if (entry < 0 || entry >= static_cast<int>(region.palette.size())) {
                throw std::runtime_error("invalid Litematica palette index " + std::to_string(entry));
            }
            auto block = region.palette[static_cast<size_t>(entry)];
            const auto x = static_cast<int32_t>(index % region.size[0]);
            const auto z = static_cast<int32_t>(index / region.size[0] % region.size[2]);
            const auto y = static_cast<int32_t>(index / (static_cast<int64_t>(region.size[0]) * region.size[2]));
            block.position = {region.origin[0] + x - lowest[0], region.origin[1] + y - lowest[1],
                              region.origin[2] + z - lowest[2]};
            model->addBlock(std::move(block));
        }
    }
    return model;
}

std::shared_ptr<SchematicModel> decodeFormat(const std::string &data, bool legacyGrass) {
    const auto payload = payloadOf(data);
    std::string lastError;
    for (const auto variant : {NbtVariant::BigEndian, NbtVariant::LittleEndian}) {
        auto root = readRoot(payload, variant, lastError);
        if (!root) {
            continue;
        }
        if (root->contains("structure")) {
            const Tag *version = root->get("format_version");
            if (version != nullptr && version->getType() == Tag::Type::Int && version->asInt() != 1) {
                throw std::runtime_error("unsupported mcstructure format_version " + std::to_string(version->asInt()));
            }
            return decodeStructure(*root, legacyGrass);
        }
        Tag document = *root;
        if (const Tag *inner = root->get("Schematic"); inner != nullptr && inner->isCompound()) {
            document = *inner;
        }
        if (document.contains("Regions")) {
            return decodeLitematic(document);
        }
        if (document.contains("Width")) {
            if (document.contains("Version")) {
                return decodeSponge(document);
            }
            return decodeLegacy(document);
        }
        lastError = "unsupported structure format; expected .schematic, .schem, .litematic, or .mcstructure";
    }
    throw std::runtime_error("decode schematic NBT: " + lastError);
}

}

std::shared_ptr<SchematicModel> decodeSchematic(const std::string &data, bool legacyGrass) {
    if (data.empty()) {
        throw std::runtime_error("decode schematic: file is empty");
    }
    if (data.size() > kMaximumFileSize) {
        throw std::runtime_error("decode schematic: file size " + std::to_string(data.size()) + " exceeds limit " +
                                 std::to_string(kMaximumFileSize));
    }
    auto model = decodeFormat(data, legacyGrass);
    const std::string options = legacyGrass ? "{\"legacy_grass\":true}" : "{\"legacy_grass\":false}";
    model->identity = hash::toHex(hash::sha256(options + std::string(1, '\0') + data));
    model->orderSections();
    return model;
}

}
