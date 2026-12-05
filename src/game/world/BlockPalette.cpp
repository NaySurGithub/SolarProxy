#include "solar/game/world/BlockPalette.h"

#include "solar/core/Compression.h"

#include "Core/NBT/NbtIo.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace solar {
namespace resources {

extern const unsigned char kBlockPaletteNbt[];
extern const std::size_t kBlockPaletteNbtSize;
extern const unsigned char kBlockDefinitionsNbt[];
extern const std::size_t kBlockDefinitionsNbtSize;

}

struct BlockPalette::VanillaData {
    std::vector<BlockState> states;
    std::unordered_set<std::string> names;
    std::unordered_set<std::string> dataDriven;
    std::unordered_map<uint32_t, size_t> byHash;
    BlockState air;
};

namespace {

constexpr size_t kMaxNbtListSize = 65536;
const std::string kAirName = "minecraft:air";

Tag readCompressedNbt(const unsigned char *data, size_t size) {
    auto decompressed = inflateStream(data, size, std::numeric_limits<size_t>::max());
    if (!decompressed) {
        return Tag::ofCompound();
    }
    try {
        ReadOnlyBinaryStream stream(std::move(*decompressed));
        EncodingSettings settings;
        settings.mMaxListSize = kMaxNbtListSize;
        stream.setEncodingSettings(settings);
        return NbtIo::readTag(stream, NbtVariant::BigEndian);
    } catch (const std::exception &) {
        return Tag::ofCompound();
    }
}

void collectDefinitionNames(const Tag &node, const std::unordered_set<std::string> &names,
                            std::unordered_set<std::string> &out) {
    if (node.getType() == Tag::Type::Compound) {
        const auto &keys = node.getKeys();
        const auto &values = node.getValues();
        for (size_t index = 0; index < keys.size(); ++index) {
            if ((keys[index] == "name" || keys[index] == "identifier") &&
                values[index].getType() == Tag::Type::String && names.count(values[index].asString()) != 0) {
                out.insert(values[index].asString());
            }
            collectDefinitionNames(values[index], names, out);
        }
        return;
    }
    if (node.getType() == Tag::Type::List) {
        for (const auto &value : node.getList()) {
            collectDefinitionNames(value, names, out);
        }
    }
}

uint64_t nameHash(const std::string &name) {
    uint64_t hash = 14695981039346656037ull;
    for (const unsigned char character : name) {
        hash *= 1099511628211ull;
        hash ^= character;
    }
    return hash;
}

uint32_t stateHash(const std::string &name, const Tag &states) {
    return static_cast<uint32_t>(BlockStateHasher::hash(name, states));
}

double tagNumber(const Tag *tag, double fallback = 0.0) {
    if (tag == nullptr) {
        return fallback;
    }
    switch (tag->getType()) {
    case Tag::Type::Byte:
        return tag->asByte();
    case Tag::Type::Short:
        return tag->asShort();
    case Tag::Type::Int:
        return tag->asInt();
    case Tag::Type::Long:
        return static_cast<double>(tag->asLong());
    case Tag::Type::Float:
        return tag->asFloat();
    case Tag::Type::Double:
        return tag->asDouble();
    default:
        return fallback;
    }
}

std::vector<Tag> stringTags(std::initializer_list<const char *> values) {
    std::vector<Tag> tags;
    for (const char *value : values) {
        tags.push_back(Tag::ofString(value));
    }
    return tags;
}

void appendTraitProperties(const Tag &traits, std::vector<std::pair<std::string, std::vector<Tag>>> &properties) {
    for (const auto &trait : traits.getList()) {
        const Tag *name = trait.get("name");
        if (name == nullptr || name->getType() != Tag::Type::String) {
            continue;
        }
        const Tag *enabled = trait.get("enabled_states");
        const auto isEnabled = [enabled](const char *state) {
            return enabled != nullptr && tagNumber(enabled->get(state)) != 0.0;
        };
        const auto &traitName = name->asString();
        if (traitName == "minecraft:connection" && isEnabled("cardinal_connections")) {
            for (const char *direction : {"north", "south", "west", "east"}) {
                properties.emplace_back(std::string("minecraft:connection_") + direction,
                                        std::vector<Tag>{Tag::ofByte(0), Tag::ofByte(1)});
            }
        } else if (traitName == "minecraft:multi_block" && isEnabled("multi_block_part")) {
            const int parts = static_cast<int>(tagNumber(trait.get("parts")));
            if (parts >= 2 && parts <= 4) {
                std::vector<Tag> values;
                for (int part = 0; part < parts; ++part) {
                    values.push_back(Tag::ofInt(part));
                }
                properties.emplace_back("minecraft:multi_block_part", std::move(values));
            }
        } else if (traitName == "minecraft:placement_direction") {
            if (isEnabled("cardinal_direction") || isEnabled("corner_and_cardinal_direction")) {
                properties.emplace_back("minecraft:cardinal_direction", stringTags({"south", "north", "west", "east"}));
            }
            if (isEnabled("facing_direction")) {
                properties.emplace_back("minecraft:facing_direction",
                                        stringTags({"down", "up", "south", "north", "west", "east"}));
            }
            if (isEnabled("corner_and_cardinal_direction")) {
                properties.emplace_back("minecraft:corner",
                                        stringTags({"none", "inner_left", "inner_right", "outer_left", "outer_right"}));
            }
        } else if (traitName == "minecraft:placement_position") {
            if (isEnabled("block_face")) {
                properties.emplace_back("minecraft:block_face",
                                        stringTags({"down", "up", "south", "north", "west", "east"}));
            }
            if (isEnabled("vertical_half")) {
                properties.emplace_back("minecraft:vertical_half", stringTags({"bottom", "top"}));
            }
        }
    }
}

std::vector<Tag> enumerateCustomStates(const Tag &definition) {
    std::vector<std::pair<std::string, std::vector<Tag>>> properties;
    if (const Tag *list = definition.get("properties"); list != nullptr && list->getType() == Tag::Type::List) {
        for (const auto &property : list->getList()) {
            const Tag *name = property.get("name");
            const Tag *values = property.get("enum");
            if (name != nullptr && values != nullptr && name->getType() == Tag::Type::String &&
                values->getType() == Tag::Type::List && !values->getList().empty()) {
                properties.emplace_back(name->asString(), values->getList());
            }
        }
    }
    if (const Tag *traits = definition.get("traits"); traits != nullptr && traits->getType() == Tag::Type::List) {
        appendTraitProperties(*traits, properties);
    }
    std::vector<Tag> states{Tag::ofCompound()};
    for (const auto &[name, values] : properties) {
        std::vector<Tag> next;
        next.reserve(states.size() * values.size());
        for (const auto &state : states) {
            for (const auto &value : values) {
                Tag expanded = state;
                expanded.put(name, value);
                next.push_back(std::move(expanded));
            }
        }
        states = std::move(next);
    }
    return states;
}

}

BlockPalette::BlockPalette() : vanilla_(vanilla()) {
}

std::shared_ptr<const BlockPalette::VanillaData> BlockPalette::vanilla() {
    static std::mutex mutex;
    static std::shared_ptr<const VanillaData> shared;
    std::lock_guard<std::mutex> guard(mutex);
    if (shared) {
        return shared;
    }
    auto data = std::make_shared<VanillaData>();
    data->air = {kAirName, Tag::ofCompound(), stateHash(kAirName, Tag::ofCompound())};
    const Tag root = readCompressedNbt(resources::kBlockPaletteNbt, resources::kBlockPaletteNbtSize);
    if (const Tag *blocks = root.get("blocks"); blocks != nullptr && blocks->getType() == Tag::Type::List) {
        data->states.reserve(blocks->getList().size());
        for (const auto &entry : blocks->getList()) {
            const Tag *name = entry.get("name");
            const Tag *states = entry.get("states");
            if (name == nullptr || states == nullptr || name->getType() != Tag::Type::String) {
                continue;
            }
            data->states.push_back({name->asString(), *states, stateHash(name->asString(), *states)});
            data->byHash.emplace(data->states.back().hash, data->states.size() - 1);
            data->names.insert(name->asString());
            if (name->asString() == kAirName) {
                data->air = data->states.back();
            }
        }
    }
    const Tag definitions = readCompressedNbt(resources::kBlockDefinitionsNbt, resources::kBlockDefinitionsNbtSize);
    collectDefinitionNames(definitions, data->names, data->dataDriven);
    shared = std::move(data);
    return shared;
}

const BlockState *BlockPalette::vanillaState(const std::string &name, const Tag &states) {
    const auto data = vanilla();
    const auto found = data->byHash.find(stateHash(name, states));
    return found == data->byHash.end() ? nullptr : &data->states[found->second];
}

void BlockPalette::configure(const StartGamePacket &packet) {
    hashed_ = packet.mBlockNetworkIdsHashed;
    custom_.clear();
    sequential_.clear();
    byHash_.clear();
    sequentialByHash_.clear();

    std::unordered_set<std::string> declared;
    for (const auto &block : packet.mBlockProperties) {
        declared.insert(block.mName);
        if (vanilla_->names.count(block.mName) != 0) {
            continue;
        }
        for (auto &states : enumerateCustomStates(block.mProperties)) {
            const auto hash = stateHash(block.mName, states);
            custom_.push_back({block.mName, std::move(states), hash});
        }
    }

    std::vector<std::pair<uint64_t, const BlockState *>> ordered;
    ordered.reserve(vanilla_->states.size() + custom_.size());
    for (const auto &state : vanilla_->states) {
        byHash_.emplace(state.hash, &state);
        if (vanilla_->dataDriven.count(state.name) != 0 && declared.count(state.name) == 0) {
            continue;
        }
        ordered.emplace_back(nameHash(state.name), &state);
    }
    for (const auto &state : custom_) {
        byHash_.emplace(state.hash, &state);
        ordered.emplace_back(nameHash(state.name), &state);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto &left, const auto &right) {
        return left.first < right.first;
    });
    sequential_.reserve(ordered.size());
    for (const auto &entry : ordered) {
        sequentialByHash_.emplace(entry.second->hash, static_cast<uint32_t>(sequential_.size()));
        sequential_.push_back(entry.second);
    }
}

bool BlockPalette::ready() const {
    return !vanilla_->states.empty();
}

bool BlockPalette::hashed() const {
    return hashed_;
}

const BlockState &BlockPalette::air() const {
    return vanilla_->air;
}

const BlockState *BlockPalette::state(uint32_t networkId) const {
    if (networkId == kImplicitAir) {
        return &vanilla_->air;
    }
    if (hashed_) {
        const auto found = byHash_.find(networkId);
        return found == byHash_.end() ? nullptr : found->second;
    }
    return networkId < sequential_.size() ? sequential_[networkId] : nullptr;
}

void BlockPalette::forEachState(const std::function<void(uint32_t networkId, const BlockState &state)> &visit) const {
    if (hashed_) {
        for (const auto &[hash, state] : byHash_) {
            visit(hash, *state);
        }
        return;
    }
    for (size_t index = 0; index < sequential_.size(); ++index) {
        visit(static_cast<uint32_t>(index), *sequential_[index]);
    }
}

std::optional<uint32_t> BlockPalette::networkId(const Tag &state) const {
    const Tag *name = state.get("name");
    const Tag *states = state.get("states");
    if (name == nullptr || states == nullptr || name->getType() != Tag::Type::String ||
        states->getType() != Tag::Type::Compound) {
        return std::nullopt;
    }
    auto blockName = name->asString();
    if (blockName.find(':') == std::string::npos) {
        blockName = "minecraft:" + blockName;
    }
    const auto hash = stateHash(blockName, *states);
    if (hashed_) {
        return byHash_.count(hash) != 0 ? std::optional<uint32_t>(hash) : std::nullopt;
    }
    const auto found = sequentialByHash_.find(hash);
    return found == sequentialByHash_.end() ? std::nullopt : std::optional<uint32_t>(found->second);
}

}
