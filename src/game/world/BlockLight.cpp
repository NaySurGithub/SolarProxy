#include "solar/game/world/BlockLight.h"

#include "Core/Json/Json.h"

#include <unordered_map>

namespace solar::resources {
extern const unsigned char kBlockLight[];
extern const std::size_t kBlockLightSize;
}

namespace solar {

const BlockLightInfo &blockLight(const std::string &name) {
    static const std::unordered_map<std::string, BlockLightInfo> table = [] {
        std::unordered_map<std::string, BlockLightInfo> result;
        const std::string raw(reinterpret_cast<const char *>(resources::kBlockLight), resources::kBlockLightSize);
        const auto root = json::parse(raw);
        const auto *blocks = root == nullptr ? nullptr : root->get("blocks");
        if (blocks == nullptr || !blocks->isArray()) {
            return result;
        }
        for (const auto &entry : blocks->mArray) {
            const auto *blockName = entry->get("name");
            if (blockName == nullptr) {
                continue;
            }
            BlockLightInfo info;
            if (const auto *emission = entry->get("emission")) {
                info.emission = static_cast<uint8_t>(emission->number());
            }
            if (const auto *filter = entry->get("filter")) {
                info.filter = static_cast<uint8_t>(filter->number());
            }
            result.emplace(blockName->string(), info);
        }
        return result;
    }();
    static const BlockLightInfo none;
    const auto found = table.find(name);
    return found == table.end() ? none : found->second;
}

}
