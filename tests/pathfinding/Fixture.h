#pragma once

#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/WaypointStore.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"

#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace pathfind_test {

inline void require(bool value, const std::string &message) {
    if (!value) throw std::runtime_error(message);
}

inline bool near(double left, double right) { return std::abs(left - right) < 0.001; }

class Context : public solar::ModuleContext {
public:
    explicit Context(bool creative = false)
        : world_(identity_), inventory_(*this), teleporter_(*this, world_, blocks_),
          interactor_(*this, world_, blocks_) {
        StartGamePacket start;
        start.mUniqueActorId = 1;
        start.mRuntimeActorId = 1;
        start.mDimensionId = 0;
        start.mPlayerGameType = creative ? GameType::Creative : GameType::Survival;
        start.mPlayerPosition = {0.5f, 65.0f + solar::kPlayerEyeHeight, 0.5f};
        start.mRotation = {0.0f, 0.0f};
        start.mBlockNetworkIdsHashed = false;
        world_.observe(solar::PacketDirection::ServerToClient, start);
        blocks_.observe(solar::PacketDirection::ServerToClient, start);
        PlayerAuthInputPacket grounded;
        grounded.mPosition = start.mPlayerPosition;
        grounded.mRotation = {};
        grounded.mDelta = {};
        grounded.mInputData = {static_cast<int32_t>(PlayerAuthInputData::VerticalCollision)};
        world_.observe(solar::PacketDirection::ClientToServer, grounded);
    }

    void flatChunk(int chunkX = 0, int chunkZ = 0) {
        std::optional<uint32_t> stone;
        blocks_.palette().forEachState([&](uint32_t id, const solar::BlockState &state) {
            if (state.name == "minecraft:stone" && !stone) stone = id;
        });
        require(stone.has_value(), "Fixture requires vanilla stone in the block palette");
        solar::SubChunk section;
        for (int x = 0; x < 16; ++x)
            for (int z = 0; z < 16; ++z) section.set(0, x, 0, z, *stone);
        LevelChunkPacket chunk;
        chunk.mChunkX = chunkX;
        chunk.mChunkZ = chunkZ;
        chunk.mDimension = blocks_.dimension();
        chunk.mCachingEnabled = false;
        chunk.mRequestSubChunks = false;
        chunk.mSubChunksLength = 1;
        chunk.mData = section.encode(4, blocks_.airNetworkId(), [](uint32_t id) { return id; });
        blocks_.observe(solar::PacketDirection::ServerToClient, chunk);
        require(blocks_.isLoaded(chunkX * 16, 65, chunkZ * 16), "Fixture chunk failed to load");
    }

    void dimension(int dimension) {
        ChangeDimensionPacket change;
        change.mDimension = dimension;
        change.mPosition = world_.player().position;
        world_.observe(solar::PacketDirection::ServerToClient, change);
        blocks_.observe(solar::PacketDirection::ServerToClient, change);
    }

    void solidChunk(int top = 64) {
        std::optional<uint32_t> stone;
        blocks_.palette().forEachState([&](uint32_t id, const solar::BlockState &state) {
            if (state.name == "minecraft:stone" && !stone) stone = id;
        });
        require(stone.has_value() && top >= 0 && top < 320, "Invalid solid chunk fixture");
        LevelChunkPacket chunk;
        chunk.mChunkX = chunk.mChunkZ = 0;
        chunk.mDimension = blocks_.dimension();
        chunk.mCachingEnabled = false;
        chunk.mRequestSubChunks = false;
        chunk.mSubChunksLength = static_cast<uint32_t>(top / 16 + 1);
        for (int sectionY = 0; sectionY <= top / 16; ++sectionY) {
            solar::SubChunk section;
            for (int x = 0; x < 16; ++x)
                for (int z = 0; z < 16; ++z)
                    for (int y = 0; y < 16 && sectionY * 16 + y <= top; ++y)
                        section.set(0, x, y, z, *stone);
            chunk.mData += section.encode(sectionY, blocks_.airNetworkId(), [](uint32_t id) { return id; });
        }
        blocks_.observe(solar::PacketDirection::ServerToClient, chunk);
        require(blocks_.blockAt(8, top, 8).found(), "Solid chunk failed to load");
    }

    void block(const solar::BlockPos &position, const std::string &name) {
        std::optional<uint32_t> networkId;
        blocks_.palette().forEachState([&](uint32_t id, const solar::BlockState &state) {
            if (state.name == name && !networkId) networkId = id;
        });
        require(networkId.has_value(), "Fixture block is absent from palette: " + name);
        UpdateBlockPacket update;
        update.mBlockPosition = {position.x, position.y, position.z};
        update.mRuntimeId = *networkId;
        update.mDataLayer = 0;
        update.mFlags = UpdateBlockPacket::All;
        blocks_.observe(solar::PacketDirection::ServerToClient, update);
    }

    void position(const solar::Position &feet) {
        world_.setPlayerPosition({static_cast<float>(feet.x),
                                  static_cast<float>(feet.y + solar::kPlayerEyeHeight),
                                  static_cast<float>(feet.z)});
    }

    PlayerAuthInputPacket input(bool manual = false) {
        PlayerAuthInputPacket packet;
        packet.mPosition = world_.player().position;
        packet.mRotation = {world_.player().pitch, world_.player().yaw, world_.player().headYaw};
        packet.mDelta = {};
        packet.mTick = world_.player().tick + 1;
        packet.mInputData = {static_cast<int32_t>(PlayerAuthInputData::VerticalCollision)};
        packet.mRawMoveVectorY = manual ? 1.0f : 0.0f;
        bool rewritten = false;
        teleporter_.interceptClient(packet, rewritten);
        interactor_.drive(packet);
        world_.observe(solar::PacketDirection::ClientToServer, packet);
        return packet;
    }

    template <class PacketType> void worldPacket(const PacketType &packet) {
        world_.observe(solar::PacketDirection::ServerToClient, packet);
    }

    template <class PacketType> void clientPacket(const PacketType &packet) {
        world_.observe(solar::PacketDirection::ClientToServer, packet);
    }

    void sendToPlayer(const Packet &packet) override { playerPackets.push_back(packet.getId()); }
    void sendToServer(const Packet &packet) override { serverPackets.push_back(packet.getId()); }
    void flushServer() override {}
    void message(const std::string &text) override { messages.push_back(text); }
    void sendChat(const std::string &) override { throw std::runtime_error("Unexpected chat"); }
    void showForm(const solar::CustomForm &form, solar::FormResponse response) override {
        lastForm = form.json();
        formResponse = std::move(response);
    }
    void showMenu(const solar::MenuForm &form, solar::MenuResponse response) override {
        lastMenu = form.json();
        menuResponse = std::move(response);
    }
    const ClientIdentityData &identity() const override { return identity_; }
    const solar::Logger &logger() const override { return logger_; }
    const solar::World &world() const override { return world_; }
    solar::Inventory &inventory() override { return inventory_; }
    const solar::BlockWorld &blocks() const override { return blocks_; }
    solar::Teleporter &teleporter() override { return teleporter_; }
    solar::BlockInteractor &interactor() override { return interactor_; }
    solar::FriendList &friends() override { throw std::runtime_error("Unexpected friends"); }
    solar::WaypointStore &waypoints() override { return waypoints_; }
    std::shared_ptr<const solar::LoadedSchematic> schematic() const override { return {}; }
    solar::SchematicPlacements &schematicPlacements() override { throw std::runtime_error("Unexpected schematic"); }
    std::string serverAddress() const override { return "fixture.example:19132"; }
    solar::Automation &automation() override { return automation_; }
    std::vector<std::string> itemNames() const override { return {}; }
    solar::ModuleHost *moduleHost() override { return host_; }
    void host(solar::ModuleHost *value) { host_ = value; }
    void refreshCommands() override {}
    bool relog() override { throw std::runtime_error("Unexpected relog"); }

    std::vector<std::string> messages;
    std::vector<MinecraftPacketIds> playerPackets;
    std::vector<MinecraftPacketIds> serverPackets;
    std::string lastForm;
    std::string lastMenu;
    solar::FormResponse formResponse;
    solar::MenuResponse menuResponse;

private:
    ClientIdentityData identity_{};
    solar::Logger logger_;
    solar::World world_;
    solar::Inventory inventory_;
    solar::BlockWorld blocks_;
    solar::Teleporter teleporter_;
    solar::BlockInteractor interactor_;
    solar::WaypointStore waypoints_;
    solar::Automation automation_;
    solar::ModuleHost *host_ = nullptr;
};

}
