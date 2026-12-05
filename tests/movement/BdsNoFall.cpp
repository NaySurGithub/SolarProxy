#include "../pathfinding/Fixture.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/core/ChatStyle.h"
#include <chrono>
#include <thread>
#include <iostream>
using pathfind_test::require;
class Context final : public pathfind_test::Context {
public:
    void sendToPlayer(const Packet &packet) override {
        if (packet.getId() == MinecraftPacketIds::UpdateBlock) updates.push_back(static_cast<const UpdateBlockPacket &>(packet));
    }
    std::vector<UpdateBlockPacket> updates;
};
int main() {
    Context context;
    context.flatChunk();
    auto config = std::make_shared<solar::ModuleConfig>();
    solar::ModuleHost host(context, config, context.logger());
    context.host(&host);
    auto *module = host.find("bdsnofall");
    auto *fly = host.find("bdsfly");
    require(module && fly, "Both BDS modules must register");
    const auto description = solar::chat::red() + "WORK FOR REALMS/FRIENDS WORLDS/BDS SERVERS";
    require(module->info().description == description && fly->info().description == description, "BDS descriptions must contain only the red compatibility text");
    host.setEnabled(*fly, true);
    host.setEnabled(*module, true);
    require(!host.isEnabled(*fly), "BDS platform owners must be mutually exclusive");
    auto input = [&](float feetY, float delta, bool ground = false) {
        auto packet = std::make_shared<PlayerAuthInputPacket>();
        packet->mPosition = {8.5f, feetY + solar::kPlayerEyeHeight, 8.5f};
        packet->mDelta = {0, delta, 0};
        if (ground) packet->mInputData.push_back(static_cast<int32_t>(PlayerAuthInputData::VerticalCollision));
        context.clientPacket(*packet);
        solar::PacketEvent event(solar::PacketDirection::ClientToServer, packet, context);
        host.dispatchLate(event);
        require(!event.modified(), "BdsNoFall must not spoof server-bound movement");
    };
    input(75, 0);
    input(74, -1);
    require(context.updates.empty(), "No support before two blocks of descent");
    input(73, -1);
    require(context.updates.size() == 9, "Two blocks of descent must immediately create nine support blocks");
    for (const auto &packet : context.updates) {
        require(packet.mBlockPosition.y == 72, "Support must be under the current feet");
        require(context.blocks().palette().state(packet.mRuntimeId)->name == "minecraft:invisible_bedrock", "Must reuse BdsFly platform");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(110));
    host.tick();
    require(context.updates.size() == 18, "Temporary platform must despawn");
    input(72, -1);
    require(context.updates.size() == 18, "Must wait for next two-block interval");
    input(71, -1);
    require(context.updates.size() == 27, "Next two blocks must create another pulse");
    input(71, 0, true);
    require(context.updates.size() == 36, "Landing must remove support immediately");
    input(70, -1);
    require(context.updates.size() == 36, "Landing resets descent counter");
    input(69, -1);
    require(context.updates.size() == 45, "New descent must trigger a fresh pulse");
    host.setEnabled(*module, false);
    require(context.updates.size() == 54 && context.serverPackets.empty(), "Disable must restore client blocks without server edits");
    std::cout << "BdsNoFall pulse and restoration checks passed\n";
}
