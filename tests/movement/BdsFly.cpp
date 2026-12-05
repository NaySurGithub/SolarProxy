#include "../pathfinding/Fixture.h"
#include "solar/interface/module/ModuleHost.h"
#include <iostream>
#include <limits>
#include <set>

using pathfind_test::require;
class Context final : public pathfind_test::Context {
public:
    void sendToPlayer(const Packet &packet) override {
        if (packet.getId() == MinecraftPacketIds::UpdateBlock)
            updates.push_back(static_cast<const UpdateBlockPacket &>(packet));
    }
    std::vector<UpdateBlockPacket> updates;
};
int main() {
    Context context;
    context.flatChunk();
    context.position({8.5, 70.0, 8.5});
    auto config = std::make_shared<solar::ModuleConfig>();
    solar::ModuleHost host(context, config, context.logger());
    context.host(&host);
    auto *module = host.find("bdsfly");
    require(module != nullptr, "BdsFly command alias must register");
    host.setEnabled(*module, true);
    host.tick();
    require(context.updates.size() == 9, "Platform must contain nine blocks");
    std::set<solar::BlockPos> positions;
    for (const auto &packet : context.updates) {
        require(packet.mBlockPosition.y == 69, "Platform must use eye-height formula");
        const auto *state = context.blocks().palette().state(packet.mRuntimeId);
        require(state && state->name == "minecraft:invisible_bedrock", "Platform must be invisible bedrock");
        require(context.blocks().blockAt(packet.mBlockPosition.x, 69, packet.mBlockPosition.z).state->name == "minecraft:air",
                "Local platform must not alter authoritative world");
        positions.insert({packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z});
    }
    require(positions.size() == 9 && context.serverPackets.empty(), "No platform packet may be sent to server");
    host.tick();
    require(context.updates.size() == 9, "Stationary platform must not spam packets");
    context.position({9.5, 70, 8.5});
    host.tick();
    require(context.updates.size() == 15, "Moving one block must restore three and add three");
    context.block({9, 69, 8}, "minecraft:stone");
    host.setEnabled(*module, false);
    bool restoredStone = false;
    for (size_t i = 15; i < context.updates.size(); ++i) {
        const auto &packet = context.updates[i];
        if (packet.mBlockPosition.x == 9 && packet.mBlockPosition.z == 8) {
            const auto *state = context.blocks().palette().state(packet.mRuntimeId);
            restoredStone = state && state->name == "minecraft:stone";
        }
    }
    require(restoredStone, "Restoration must use newest server state");
    context.updates.clear();
    host.setEnabled(*module, true);
    host.tick();
    require(context.updates.size() == 8, "Real solid blocks must not be replaced");
    context.position({std::numeric_limits<double>::quiet_NaN(), 70, 8.5});
    host.tick();
    require(context.updates.size() == 16, "Invalid position must safely restore platform");
    context.updates.clear();
    context.position({8.5, 70, 8.5});
    host.tick();
    require(context.updates.size() == 8, "Platform must recover after invalid coordinates");
    context.updates.clear();
    context.position({8.5, 71.1, 8.5});
    auto jump = std::make_shared<PlayerAuthInputPacket>(context.input());
    jump->mInputData.push_back(static_cast<int32_t>(PlayerAuthInputData::StartJumping));
    solar::PacketEvent movement(solar::PacketDirection::ClientToServer, jump, context);
    host.dispatchLate(movement);
    require(context.updates.size() == 17, "Jump must restore eight and add nine immediately without a module tick");
    for (size_t i = 8; i < context.updates.size(); ++i)
        require(context.updates[i].mBlockPosition.y == 70, "Jump support must follow the latest input position");
    host.tick();
    require(context.updates.size() == 17, "Following module tick must not duplicate jump updates");
    context.dimension(1);
    context.updates.clear();
    host.tick();
    host.setEnabled(*module, false);
    require(context.updates.empty(), "Dimension change must never restore old-world blocks");
    require(context.serverPackets.empty(), "BdsFly must remain entirely client-side");
    std::cout << "BdsFly local platform regression checks passed\n";
}
