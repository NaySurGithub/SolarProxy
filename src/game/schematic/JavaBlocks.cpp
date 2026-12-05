#include "solar/game/schematic/JavaBlocks.h"

#include "solar/core/Compression.h"

#include "Core/Json/Json.h"

#include <cctype>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace solar::resources {
extern const unsigned char kJavaBlocks[];
extern const std::size_t kJavaBlocksSize;
}

namespace solar {
namespace {

constexpr int32_t kSourceVersion = (1 << 24) | (26 << 16) | (30 << 8);
const std::string kNamespace = "minecraft:";

struct ConversionData {
    std::unordered_map<std::string, std::string> states;
    std::unordered_map<std::string, std::map<std::string, std::string>> defaults;
    std::unordered_map<std::string, std::string> legacy;
};

const ConversionData &conversion() {
    static const ConversionData data = [] {
        const auto raw = inflateStream(resources::kJavaBlocks, resources::kJavaBlocksSize,
                                       std::numeric_limits<size_t>::max());
        if (!raw) {
            throw std::runtime_error("load Java block mapping: invalid archive");
        }
        const auto root = json::parse(*raw);
        if (root == nullptr || root->mType != json::Value::Type::Object) {
            throw std::runtime_error("load Java block mapping: invalid document");
        }
        ConversionData result;
        if (const auto found = root->mObject.find("states"); found != root->mObject.end()) {
            for (const auto &[key, value] : found->second->mObject) {
                result.states.emplace(key, value->mString);
            }
        }
        if (const auto found = root->mObject.find("defaults"); found != root->mObject.end()) {
            for (const auto &[block, properties] : found->second->mObject) {
                auto &entry = result.defaults[block];
                for (const auto &[key, value] : properties->mObject) {
                    entry.emplace(key, value->mString);
                }
            }
        }
        if (const auto found = root->mObject.find("legacy"); found != root->mObject.end()) {
            for (const auto &[key, value] : found->second->mObject) {
                result.legacy.emplace(key, value->mString);
            }
        }
        return result;
    }();
    return data;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

bool containsAny(const std::string &text, const char *characters) {
    return text.find_first_of(characters) != std::string::npos;
}

bool endsWith(const std::string &text, const std::string &suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

JavaBlockState migrateLegacy(JavaBlockState state) {
    if (state.name == "minecraft:cauldron") {
        const auto level = state.properties.find("level");
        if (level != state.properties.end() && level->second != "0") {
            state.name = "minecraft:water_cauldron";
        } else {
            state.properties.erase("level");
        }
    } else if (endsWith(state.name, "_wall")) {
        for (const char *side : {"north", "south", "east", "west"}) {
            const auto found = state.properties.find(side);
            if (found == state.properties.end()) {
                continue;
            }
            if (found->second == "true") {
                found->second = "low";
            } else if (found->second == "false") {
                found->second = "none";
            }
        }
    }
    return state;
}

Tag bedrockValue(const std::string &value) {
    if (value == "true") {
        return Tag::ofByte(1);
    }
    if (value == "false") {
        return Tag::ofByte(0);
    }
    try {
        size_t used = 0;
        const long long number = std::stoll(value, &used, 10);
        if (used == value.size() && number >= std::numeric_limits<int32_t>::min() &&
            number <= std::numeric_limits<int32_t>::max()) {
            return Tag::ofInt(static_cast<int32_t>(number));
        }
    } catch (const std::exception &) {
    }
    return Tag::ofString(value);
}

}

std::string JavaBlockState::str() const {
    std::string result = name + "[";
    bool first = true;
    for (const auto &[key, value] : properties) {
        if (!first) {
            result += ',';
        }
        first = false;
        result += key + "=" + value;
    }
    return result + "]";
}

JavaBlockState parseJavaState(const std::string &value) {
    const auto text = trimmed(value);
    const auto bracket = text.find('[');
    auto name = trimmed(text.substr(0, bracket));
    if (name.empty() || containsAny(name, " ,]\t\r\n")) {
        throw std::runtime_error("invalid block name \"" + name + "\"");
    }
    if (name.find(':') == std::string::npos) {
        name = kNamespace + name;
    }
    JavaBlockState state{name, {}};
    if (bracket == std::string::npos) {
        return state;
    }
    auto raw = text.substr(bracket + 1);
    if (raw.empty() || raw.back() != ']') {
        throw std::runtime_error("unterminated properties in \"" + value + "\"");
    }
    raw.pop_back();
    if (raw.empty()) {
        return state;
    }
    size_t start = 0;
    while (start <= raw.size()) {
        const auto end = raw.find(',', start);
        const auto pair = raw.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const auto equals = pair.find('=');
        const auto key = trimmed(pair.substr(0, equals));
        const auto entry = equals == std::string::npos ? std::string() : trimmed(pair.substr(equals + 1));
        if (equals == std::string::npos || key.empty() || entry.empty() || containsAny(key + entry, "[]= \t\r\n")) {
            throw std::runtime_error("invalid block property \"" + pair + "\"");
        }
        if (!state.properties.emplace(key, entry).second) {
            throw std::runtime_error("duplicate block property \"" + key + "\"");
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return state;
}

VersionedBlockState resolveJavaState(JavaBlockState state) {
    const auto &data = conversion();
    if (state.name == "minecraft:grass") {
        state.name = "minecraft:short_grass";
    } else if (state.name == "minecraft:grass_path") {
        state.name = "minecraft:dirt_path";
    } else if (state.name == "minecraft:sign") {
        state.name = "minecraft:oak_sign";
    } else if (state.name == "minecraft:wall_sign") {
        state.name = "minecraft:oak_wall_sign";
    }
    const auto defaults = data.defaults.find(state.name);
    if (defaults == data.defaults.end()) {
        throw std::runtime_error("unsupported Java block \"" + state.name + "\"");
    }
    auto properties = defaults->second;
    for (const auto &[key, value] : state.properties) {
        if (defaults->second.count(key) == 0) {
            throw std::runtime_error("unknown Java property \"" + key + "\" for " + state.name);
        }
        properties[key] = value;
    }
    const JavaBlockState full{state.name, properties};
    const auto mapped = data.states.find(full.str());
    if (mapped == data.states.end()) {
        throw std::runtime_error("unsupported Java block state " + state.str());
    }
    const auto bedrock = parseJavaState(mapped->second);
    if (bedrock.name == "minecraft:air" && state.name != "minecraft:air" && state.name != "minecraft:cave_air" &&
        state.name != "minecraft:void_air") {
        throw std::runtime_error("java block " + state.name + " has no Bedrock equivalent");
    }
    VersionedBlockState source{bedrock.name, Tag::ofCompound(), kSourceVersion};
    for (const auto &[key, value] : bedrock.properties) {
        source.states.put(key, bedrockValue(value));
    }
    auto resolved = resolveBedrockState(source);
    if (!resolved) {
        throw std::runtime_error("mapped Java block " + state.str() + " is unavailable in the Bedrock registry");
    }
    return *resolved;
}

VersionedBlockState resolveLegacyJavaBlock(uint16_t id, uint8_t metadata) {
    const auto &data = conversion();
    const auto found = data.legacy.find(std::to_string(id) + ":" + std::to_string(metadata));
    if (found == data.legacy.end()) {
        throw std::runtime_error("unsupported legacy Java block " + std::to_string(id) + ":" +
                                 std::to_string(metadata));
    }
    return resolveJavaState(migrateLegacy(parseJavaState(found->second)));
}

}
