#include "../pathfinding/Fixture.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/core/ChatStyle.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include <chrono>
#include <thread>
#include <limits>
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
    context.position({8.5, 70, 8.5});
    auto config = std::make_shared<solar::ModuleConfig>();
    solar::ModuleHost host(context, config, context.logger());
    context.host(&host);
    auto *module = host.find("bdsvelocity");
    auto *fly = host.find("bdsfly");
    require(module && fly && module->settings().empty(), "BdsVelocity must register without settings");
    require(module->info().description == solar::chat::red() + "WORK FOR REALMS/FRIENDS WORLDS/BDS SERVERS", "BDS description must be exactly the red compatibility text");
    host.setEnabled(*fly, true);
    host.setEnabled(*module, true);
    require(host.isEnabled(*fly), "Velocity must coexist with BdsFly");
    host.setEnabled(*fly, false);
    auto hit = [&](float x, float z, uint64_t actor = 1) {
        auto packet = std::make_shared<SetActorMotionPacket>();
        packet->mRuntimeActorId = actor; packet->mMotion = {x, 0.3f, z}; packet->mTick = 1;
        solar::PacketEvent event(solar::PacketDirection::ServerToClient, packet, context);
        host.dispatch(event);
        require(!event.cancelled() && !event.modified() && packet->mMotion.x == x && packet->mMotion.z == z,
                "Wall mode must preserve the original motion");
    };
    hit(0.4f, 0, 42);
    hit(0, 0);
    require(context.updates.empty(), "Ignore other actors and vertical-only motion");
    hit(0.4f, 0);
    require(context.updates.size() == 9, "Horizontal recoil must immediately create a 3x3 wall");
    for (const auto &packet : context.updates) {
        require(packet.mBlockPosition.x == 9 && packet.mBlockPosition.y >= 70 && packet.mBlockPosition.y <= 72,
                "Wall must be outside player's body in push direction");
        require(context.blocks().palette().state(packet.mRuntimeId)->name == "minecraft:invisible_bedrock", "Wall must use invisible bedrock");
        require(context.blocks().blockAt(packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z).state->name == "minecraft:air",
                "Authoritative world must remain unchanged");
    }
    context.block({9, 70, 8}, "minecraft:stone");
    host.setEnabled(*module, false);
    bool restoredStone = false;
    for (size_t i = 9; i < context.updates.size(); ++i) {
        const auto &packet = context.updates[i];
        if (packet.mBlockPosition.x == 9 && packet.mBlockPosition.y == 70 && packet.mBlockPosition.z == 8)
            restoredStone = context.blocks().palette().state(packet.mRuntimeId)->name == "minecraft:stone";
    }
    require(restoredStone && context.updates.size() == 18, "Disable must restore the latest server state");
    host.setEnabled(*module, true);
    context.updates.clear();
    hit(0.2f, -0.8f);
    require(context.updates.size() == 9, "Diagonal recoil must choose the dominant wall direction");
    for (const auto &packet : context.updates) require(packet.mBlockPosition.z == 7, "Negative Z recoil needs a negative Z wall");
    std::this_thread::sleep_for(std::chrono::milliseconds(210));
    module->onTick(context);
    require(context.updates.size() == 18, "Wall must disappear after its temporary lifetime");
    context.updates.clear();
    hit(0.4f, 0);
    require(context.updates.size() == 8, "Wall must not replace existing stone");
    context.dimension(1);
    context.updates.clear();
    module->onTick(context);
    host.setEnabled(*module, false);
    require(context.updates.empty(), "Must not restore old-dimension blocks");
    require(context.serverPackets.empty(), "Wall packets must never go to the server");
    std::cout << "BdsVelocity wall direction and restoration checks passed\n";
}
