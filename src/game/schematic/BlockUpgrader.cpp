#include "solar/game/schematic/BlockUpgrader.h"

#include "solar/game/world/BlockPalette.h"

#include "Core/Json/Json.h"

#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace solar::resources {
extern const unsigned char kBlockUpgradeSchemas[];
extern const std::size_t kBlockUpgradeSchemasSize;
}

namespace solar {
namespace {

struct FlattenInfo {
    std::string prefix;
    std::string property;
    std::string suffix;
    std::map<std::string, std::string> valueRemaps;
    std::string type;
};

struct ValueRemap {
    Tag from;
    Tag to;
};

struct StateRemap {
    std::vector<std::pair<std::string, Tag>> oldProperties;
    std::string newName;
    FlattenInfo newFlattenedName;
    std::vector<std::pair<std::string, Tag>> newProperties;
    std::vector<std::string> copiedProperties;
};

struct Schema {
    int32_t id = 0;
    std::map<std::string, std::string> renamedIds;
    std::map<std::string, std::vector<std::pair<std::string, Tag>>> addedProperties;
    std::map<std::string, std::vector<std::string>> removedProperties;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> renamedProperties;
    std::map<std::string, FlattenInfo> flattenedProperties;
    std::map<std::string, std::map<std::string, std::vector<ValueRemap>>> remappedPropertyValues;
    std::map<std::string, std::vector<StateRemap>> remappedStates;
};

const json::Value *field(const json::Value &object, const std::string &key) {
    const auto found = object.mObject.find(key);
    return found == object.mObject.end() ? nullptr : found->second.get();
}

int32_t integer(const json::Value &object, const std::string &key) {
    const auto *value = field(object, key);
    return value == nullptr ? 0 : static_cast<int32_t>(value->mNumber);
}

std::string text(const json::Value &object, const std::string &key) {
    const auto *value = field(object, key);
    return value == nullptr ? std::string() : value->mString;
}

Tag tagOf(const json::Value &model) {
    if (const auto *value = field(model, "byte")) {
        return Tag::ofByte(static_cast<int8_t>(static_cast<int>(value->mNumber)));
    }
    if (const auto *value = field(model, "int")) {
        return Tag::ofInt(static_cast<int32_t>(value->mNumber));
    }
    if (const auto *value = field(model, "string")) {
        return Tag::ofString(value->mString);
    }
    throw std::runtime_error("invalid block upgrade schema tag");
}

std::vector<std::pair<std::string, Tag>> tagMap(const json::Value *object) {
    std::vector<std::pair<std::string, Tag>> result;
    if (object == nullptr) {
        return result;
    }
    for (const auto &key : object->mKeys) {
        result.emplace_back(key, tagOf(*object->mObject.at(key)));
    }
    return result;
}

FlattenInfo flattenOf(const json::Value *object) {
    FlattenInfo info;
    if (object == nullptr) {
        return info;
    }
    info.prefix = text(*object, "prefix");
    info.property = text(*object, "flattenedProperty");
    info.suffix = text(*object, "suffix");
    info.type = text(*object, "flattenedPropertyType");
    if (const auto *remaps = field(*object, "flattenedValueRemaps")) {
        for (const auto &key : remaps->mKeys) {
            info.valueRemaps[key] = remaps->mObject.at(key)->mString;
        }
    }
    return info;
}

Schema parseSchema(const json::Value &model) {
    Schema schema;
    schema.id = (integer(model, "maxVersionMajor") << 24) | (integer(model, "maxVersionMinor") << 16) |
                (integer(model, "maxVersionPatch") << 8) | integer(model, "maxVersionRevision");
    if (const auto *renamed = field(model, "renamedIds")) {
        for (const auto &key : renamed->mKeys) {
            schema.renamedIds[key] = renamed->mObject.at(key)->mString;
        }
    }
    if (const auto *added = field(model, "addedProperties")) {
        for (const auto &key : added->mKeys) {
            schema.addedProperties[key] = tagMap(added->mObject.at(key).get());
        }
    }
    if (const auto *removed = field(model, "removedProperties")) {
        for (const auto &key : removed->mKeys) {
            for (const auto &entry : removed->mObject.at(key)->mArray) {
                schema.removedProperties[key].push_back(entry->mString);
            }
        }
    }
    if (const auto *renamed = field(model, "renamedProperties")) {
        for (const auto &key : renamed->mKeys) {
            const auto &properties = *renamed->mObject.at(key);
            for (const auto &property : properties.mKeys) {
                schema.renamedProperties[key].emplace_back(property, properties.mObject.at(property)->mString);
            }
        }
    }
    if (const auto *flattened = field(model, "flattenedProperties")) {
        for (const auto &key : flattened->mKeys) {
            schema.flattenedProperties[key] = flattenOf(flattened->mObject.at(key).get());
        }
    }
    std::map<std::string, std::vector<ValueRemap>> index;
    if (const auto *values = field(model, "remappedPropertyValuesIndex")) {
        for (const auto &key : values->mKeys) {
            for (const auto &entry : values->mObject.at(key)->mArray) {
                index[key].push_back({tagOf(*field(*entry, "old")), tagOf(*field(*entry, "new"))});
            }
        }
    }
    if (const auto *remapped = field(model, "remappedPropertyValues")) {
        for (const auto &key : remapped->mKeys) {
            const auto &properties = *remapped->mObject.at(key);
            for (const auto &property : properties.mKeys) {
                const auto &mapping = properties.mObject.at(property)->mString;
                const auto found = index.find(mapping);
                if (found == index.end()) {
                    throw std::runtime_error("missing key from block upgrade schema values index: " + mapping);
                }
                schema.remappedPropertyValues[key][property] = found->second;
            }
        }
    }
    if (const auto *states = field(model, "remappedStates")) {
        for (const auto &key : states->mKeys) {
            for (const auto &entry : states->mObject.at(key)->mArray) {
                StateRemap remap;
                remap.oldProperties = tagMap(field(*entry, "oldState"));
                remap.newName = text(*entry, "newName");
                remap.newFlattenedName = flattenOf(field(*entry, "newFlattenedName"));
                remap.newProperties = tagMap(field(*entry, "newState"));
                if (const auto *copied = field(*entry, "copiedState")) {
                    for (const auto &name : copied->mArray) {
                        remap.copiedProperties.push_back(name->mString);
                    }
                }
                schema.remappedStates[key].push_back(std::move(remap));
            }
        }
    }
    return schema;
}

const std::vector<Schema> &schemas() {
    static const std::vector<Schema> loaded = [] {
        std::vector<Schema> result;
        const std::string raw(reinterpret_cast<const char *>(resources::kBlockUpgradeSchemas),
                              resources::kBlockUpgradeSchemasSize);
        const auto root = json::parse(raw);
        if (root == nullptr || root->mType != json::Value::Type::Array) {
            throw std::runtime_error("invalid embedded block upgrade schemas");
        }
        for (const auto &entry : root->mArray) {
            result.push_back(parseSchema(*entry));
        }
        return result;
    }();
    return loaded;
}

std::pair<std::string, Tag> applyFlattened(const FlattenInfo &info, const std::string &oldName, Tag properties) {
    std::string key;
    const Tag *value = properties.get(info.property);
    const std::string type = info.type.empty() ? "string" : info.type;
    if (value != nullptr) {
        if (type == "string" && value->getType() == Tag::Type::String) {
            key = value->asString();
        } else if (type == "int" && value->getType() == Tag::Type::Int) {
            key = std::to_string(value->asInt());
        } else if (type == "byte" && value->getType() == Tag::Type::Byte) {
            key = std::to_string(static_cast<int>(static_cast<uint8_t>(value->asByte())));
        } else if (type != "string" && type != "int" && type != "byte") {
            throw std::runtime_error("unsupported flattened property type: " + type);
        }
    }
    if (key.empty()) {
        return {oldName, std::move(properties)};
    }
    properties.remove(info.property);
    const auto remap = info.valueRemaps.find(key);
    const auto embedded = remap == info.valueRemaps.end() ? key : remap->second;
    return {info.prefix + embedded + info.suffix, std::move(properties)};
}

Tag locateNewValue(const Schema &schema, const std::string &oldName, const std::string &property, const Tag &oldValue) {
    const auto block = schema.remappedPropertyValues.find(oldName);
    if (block != schema.remappedPropertyValues.end()) {
        const auto remaps = block->second.find(property);
        if (remaps != block->second.end()) {
            for (const auto &pair : remaps->second) {
                if (pair.from == oldValue) {
                    return pair.to;
                }
            }
        }
    }
    return oldValue;
}

bool applyAdded(const Schema &schema, const std::string &oldName, Tag &properties) {
    bool modified = false;
    const auto found = schema.addedProperties.find(oldName);
    if (found == schema.addedProperties.end()) {
        return false;
    }
    for (const auto &[name, value] : found->second) {
        if (!properties.contains(name)) {
            properties.put(name, value);
            modified = true;
        }
    }
    return modified;
}

bool applyRemoved(const Schema &schema, const std::string &oldName, Tag &properties) {
    bool modified = false;
    const auto found = schema.removedProperties.find(oldName);
    if (found == schema.removedProperties.end()) {
        return false;
    }
    for (const auto &name : found->second) {
        modified = properties.remove(name) || modified;
    }
    return modified;
}

bool applyRenamed(const Schema &schema, const std::string &oldName, Tag &properties) {
    bool modified = false;
    const auto found = schema.renamedProperties.find(oldName);
    if (found == schema.renamedProperties.end()) {
        return false;
    }
    for (const auto &[oldProperty, newProperty] : found->second) {
        const Tag *value = properties.get(oldProperty);
        if (value == nullptr) {
            continue;
        }
        const Tag oldValue = *value;
        properties.remove(oldProperty);
        modified = true;
        properties.put(newProperty, locateNewValue(schema, oldName, oldProperty, oldValue));
    }
    return modified;
}

bool applyValueChanged(const Schema &schema, const std::string &oldName, Tag &properties) {
    bool modified = false;
    const auto found = schema.remappedPropertyValues.find(oldName);
    if (found == schema.remappedPropertyValues.end()) {
        return false;
    }
    for (const auto &[property, remaps] : found->second) {
        const Tag *value = properties.get(property);
        if (value == nullptr) {
            continue;
        }
        const auto replaced = locateNewValue(schema, oldName, property, *value);
        if (replaced != *value) {
            properties.put(property, replaced);
            modified = true;
        }
    }
    return modified;
}

bool matchesRemap(const StateRemap &remap, const Tag &properties) {
    if (remap.oldProperties.size() > properties.size()) {
        return false;
    }
    for (const auto &[name, value] : remap.oldProperties) {
        const Tag *current = properties.get(name);
        if (current == nullptr || *current != value) {
            return false;
        }
    }
    return true;
}

}

VersionedBlockState upgradeBlockState(VersionedBlockState state) {
    const int32_t version = state.version;
    for (const auto &schema : schemas()) {
        if (version > schema.id) {
            continue;
        }
        const std::string oldName = state.name;
        const auto remaps = schema.remappedStates.find(oldName);
        if (remaps != schema.remappedStates.end()) {
            bool remapped = false;
            for (const auto &remap : remaps->second) {
                if (!matchesRemap(remap, state.states)) {
                    continue;
                }
                Tag properties = Tag::ofCompound();
                for (const auto &[name, value] : remap.newProperties) {
                    properties.put(name, value);
                }
                for (const auto &name : remap.copiedProperties) {
                    if (const Tag *value = state.states.get(name)) {
                        properties.put(name, *value);
                    }
                }
                auto newName = remap.newName;
                if (newName.empty()) {
                    newName = applyFlattened(remap.newFlattenedName, oldName, state.states).first;
                }
                state = {newName, std::move(properties), schema.id};
                remapped = true;
                break;
            }
            if (remapped) {
                continue;
            }
        }
        Tag properties = state.states;
        std::string name = oldName;
        const auto renamed = schema.renamedIds.find(oldName);
        const auto flattened = schema.flattenedProperties.find(oldName);
        const bool nameRenamed = renamed != schema.renamedIds.end();
        const bool flattenedName = flattened != schema.flattenedProperties.end();
        if (nameRenamed && flattenedName) {
            throw std::runtime_error("both renamedIds and flattenedProperties are set for " + oldName);
        }
        if (flattenedName) {
            auto result = applyFlattened(flattened->second, oldName, std::move(properties));
            name = std::move(result.first);
            properties = std::move(result.second);
        } else if (nameRenamed) {
            name = renamed->second;
        }
        const bool added = applyAdded(schema, oldName, properties);
        const bool removed = applyRemoved(schema, oldName, properties);
        const bool renamedProperty = applyRenamed(schema, oldName, properties);
        const bool changed = applyValueChanged(schema, oldName, properties);
        if (nameRenamed || flattenedName || added || removed || renamedProperty || changed) {
            state = {name, std::move(properties), schema.id};
        }
    }
    return state;
}

std::optional<VersionedBlockState> resolveBedrockState(const VersionedBlockState &state) {
    const auto upgraded = upgradeBlockState(state);
    const auto *resolved = BlockPalette::vanillaState(upgraded.name, upgraded.states);
    if (resolved == nullptr) {
        return std::nullopt;
    }
    return VersionedBlockState{resolved->name, resolved->states, kCurrentBlockVersion};
}

}
