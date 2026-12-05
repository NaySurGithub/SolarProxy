#include "solar/network/session/XrayBlocks.h"

#include "Protocol/Packets/ItemRegistryPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace solar {
namespace {

struct XrayBlock {
    const char *displayName;
    const char *texture;
};

constexpr std::array<XrayBlock, kXrayBlockCount> kXrayBlocks = {{
    {"Glass Stone", "solar_xray_stone"},
    {"Glass Grass", "solar_xray_grass"},
    {"Glass Dirt", "solar_xray_dirt"},
    {"Glass Gravel", "solar_xray_gravel"},
    {"Glass Deepslate", "solar_xray_stone"},
    {"Glass Calcite", "solar_xray_stone"},
    {"Glass Sand", "solar_xray_sand"},
    {"Glass Wood", "solar_xray_wood"},
    {"Glass Block", "solar_xray_unknown"},
}};

constexpr uint64_t kVanillaMaximumHash = 0xffd9f822456c7712ULL;
constexpr int32_t kFirstCustomBlockId = 10000;
constexpr int32_t kItemVersionDataDriven = 1;
constexpr int32_t kMaximumItemId = (1 << 15) - 1;

uint64_t identifierHash(const std::string &identifier) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (const unsigned char character : identifier) {
        hash *= 0x100000001b3ULL;
        hash ^= character;
    }
    return hash;
}

int32_t customBlockId(const Tag &properties) {
    const Tag *vanilla = properties.get("vanilla_block_data");
    if (vanilla == nullptr || vanilla->getType() != Tag::Type::Compound) {
        return 0;
    }
    const Tag *id = vanilla->get("block_id");
    return id != nullptr && id->getType() == Tag::Type::Int ? id->asInt() : 0;
}

Tag floatList(std::initializer_list<float> values) {
    auto list = Tag::ofList(Tag::Type::Float);
    for (const float value : values) {
        list.addToList(Tag::ofFloat(value));
    }
    return list;
}

Tag blockProperties(int32_t blockId, const XrayBlock &block) {
    auto box = Tag::ofCompound();
    box.putFloat("minX", 0.0f);
    box.putFloat("minY", 0.0f);
    box.putFloat("minZ", 0.0f);
    box.putFloat("maxX", 16.0f);
    box.putFloat("maxY", 16.0f);
    box.putFloat("maxZ", 16.0f);
    auto boxes = Tag::ofList(Tag::Type::Compound);
    boxes.addToList(std::move(box));
    auto collision = Tag::ofCompound();
    collision.putBool("enabled", true);
    collision.put("boxes", std::move(boxes));

    auto selection = Tag::ofCompound();
    selection.putBool("enabled", true);
    selection.put("origin", floatList({-8.0f, 0.0f, -8.0f}));
    selection.put("size", floatList({16.0f, 16.0f, 16.0f}));

    auto material = Tag::ofCompound();
    material.putString("texture", block.texture);
    material.putString("render_method", "blend");
    material.putBool("face_dimming", true);
    material.putBool("ambient_occlusion", false);
    auto materials = Tag::ofCompound();
    materials.put("*", std::move(material));
    auto instances = Tag::ofCompound();
    instances.put("mappings", Tag::ofCompound());
    instances.put("materials", std::move(materials));

    auto destructible = Tag::ofCompound();
    destructible.putFloat("value", 2000.0f);

    auto components = Tag::ofCompound();
    components.put("minecraft:collision_box", std::move(collision));
    components.put("minecraft:selection_box", std::move(selection));
    components.put("minecraft:unit_cube", Tag::ofCompound());
    components.put("minecraft:material_instances", std::move(instances));
    components.put("minecraft:destructible_by_mining", std::move(destructible));

    auto menu = Tag::ofCompound();
    menu.putString("category", "construction");
    menu.putString("group", "");

    auto vanilla = Tag::ofCompound();
    vanilla.putInt("block_id", blockId);

    auto properties = Tag::ofCompound();
    properties.put("components", std::move(components));
    properties.put("menu_category", std::move(menu));
    properties.putInt("molangVersion", 10);
    properties.put("vanilla_block_data", std::move(vanilla));
    return properties;
}

Tag itemData(const std::string &identifier, const XrayBlock &block) {
    auto textures = Tag::ofCompound();
    textures.putString("default", identifier);
    auto icon = Tag::ofCompound();
    icon.put("textures", std::move(textures));
    auto itemProperties = Tag::ofCompound();
    itemProperties.put("minecraft:icon", std::move(icon));
    itemProperties.putString("creative_group", "");
    itemProperties.putInt("creative_category", 1);
    itemProperties.putInt("max_stack_size", 64);
    auto displayName = Tag::ofCompound();
    displayName.putString("value", block.displayName);
    auto components = Tag::ofCompound();
    components.put("item_properties", std::move(itemProperties));
    components.put("minecraft:display_name", std::move(displayName));
    auto data = Tag::ofCompound();
    data.put("components", std::move(components));
    return data;
}

}

bool injectXrayBlocks(StartGamePacket &packet) {
    uint64_t ceiling = kVanillaMaximumHash;
    std::set<std::string> existing;
    int32_t nextBlockId = kFirstCustomBlockId;
    for (const auto &block : packet.mBlockProperties) {
        existing.insert(block.mName);
        ceiling = std::max(ceiling, identifierHash(block.mName));
        nextBlockId = std::max(nextBlockId, customBlockId(block.mProperties) + 1);
    }
    std::vector<size_t> order;
    for (size_t index = 0; index < kXrayBlockCount; ++index) {
        const std::string identifier = kXrayBlockIdentifiers[index];
        if (existing.count(identifier) != 0 || identifierHash(identifier) <= ceiling) {
            return false;
        }
        order.push_back(index);
    }
    std::sort(order.begin(), order.end(), [](size_t left, size_t right) {
        return identifierHash(kXrayBlockIdentifiers[left]) < identifierHash(kXrayBlockIdentifiers[right]);
    });
    for (const auto index : order) {
        BlockPropertyData entry;
        entry.mName = kXrayBlockIdentifiers[index];
        entry.mProperties = blockProperties(nextBlockId++, kXrayBlocks[index]);
        packet.mBlockProperties.push_back(std::move(entry));
    }
    packet.mBlockRegistryChecksum = 0;
    return true;
}

bool injectXrayItems(ItemRegistryPacket &packet) {
    std::set<std::string> names;
    std::set<int16_t> used;
    int32_t nextId = 1;
    for (const auto &entry : packet.mEntries) {
        names.insert(entry.mIdentifier);
        used.insert(entry.mRuntimeId);
        nextId = std::max(nextId, static_cast<int32_t>(entry.mRuntimeId) + 1);
    }
    const auto freeId = [&used](int32_t start) -> int32_t {
        if (start < 1 || start > kMaximumItemId) {
            start = 1;
        }
        for (int32_t id = start; id <= kMaximumItemId; ++id) {
            if (used.count(static_cast<int16_t>(id)) == 0) {
                return id;
            }
        }
        for (int32_t id = 1; id < start; ++id) {
            if (used.count(static_cast<int16_t>(id)) == 0) {
                return id;
            }
        }
        return 0;
    };
    bool changed = false;
    for (size_t index = 0; index < kXrayBlockCount; ++index) {
        const std::string identifier = kXrayBlockIdentifiers[index];
        if (names.count(identifier) != 0) {
            continue;
        }
        const int32_t runtimeId = freeId(nextId);
        if (runtimeId == 0) {
            return changed;
        }
        ItemComponentEntry entry;
        entry.mIdentifier = identifier;
        entry.mRuntimeId = static_cast<int16_t>(runtimeId);
        entry.mComponentBased = true;
        entry.mItemVersion = kItemVersionDataDriven;
        entry.mComponentData = itemData(identifier, kXrayBlocks[index]);
        packet.mEntries.push_back(std::move(entry));
        names.insert(identifier);
        used.insert(static_cast<int16_t>(runtimeId));
        nextId = runtimeId + 1;
        changed = true;
    }
    return changed;
}

}
