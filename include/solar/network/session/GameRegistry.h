#pragma once

#include "solar/game/world/BlockPalette.h"

#include "Protocol/PacketCodecContext.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"

#include <string>
#include <vector>

class ItemRegistryPacket;

namespace solar {

class GameRegistry {
public:
    GameRegistry();

    GameRegistry(const GameRegistry &) = delete;
    GameRegistry &operator=(const GameRegistry &) = delete;

    const PacketCodecContext &context() const;
    void loadBlocks(const BlockPalette &palette);
    void loadItems(const ItemRegistryPacket &packet);
    std::vector<std::string> itemNames() const;

private:
    BlockDefinitionRegistry blocks_;
    ItemDefinitionRegistry items_;
    PacketCodecContext context_;
};

}
