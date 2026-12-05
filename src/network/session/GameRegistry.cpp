#include "solar/network/session/GameRegistry.h"

#include "Protocol/Packets/ItemRegistryPacket.h"
#include "Protocol/Types/BlockDefinition.h"
#include "Protocol/Types/ItemDefinition.h"

#include <memory>

namespace solar {

GameRegistry::GameRegistry() : context_(blocks_, items_) {
}

const PacketCodecContext &GameRegistry::context() const {
    return context_;
}

void GameRegistry::loadBlocks(const BlockPalette &palette) {
    blocks_ = BlockDefinitionRegistry{};
    palette.forEachState([this](uint32_t networkId, const BlockState &state) {
        blocks_.registerDefinition(
            std::make_shared<BlockDefinition>(state.name, static_cast<int>(networkId), state.states));
    });
}

void GameRegistry::loadItems(const ItemRegistryPacket &packet) {
    items_ = ItemDefinitionRegistry{};
    for (const auto &entry : packet.mEntries) {
        items_.registerDefinition(std::make_shared<ItemDefinition>(entry.mIdentifier, entry.mRuntimeId,
                                                                   entry.mComponentBased, entry.mComponentData));
    }
}

std::vector<std::string> GameRegistry::itemNames() const {
    std::vector<std::string> names;
    for (const auto &definition : items_.getAll()) {
        if (definition != nullptr && !definition->getIdentifier().empty()) {
            names.push_back(definition->getIdentifier());
        }
    }
    return names;
}

}
