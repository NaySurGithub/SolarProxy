#pragma once

#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/ModuleHost.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>

namespace solar {
namespace bds_support {

class BdsSupport : public Module {
public:
    explicit BdsSupport(ModuleInfo info) : Module(std::move(info)) {
        setForm(chat::red() + "WORK FOR REALMS/FRIENDS WORLDS/BDS SERVERS", true);
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) { reset(); });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &) { reset(); });
        onServerPacket<LevelChunkPacket>([this](LevelChunkPacket &packet, PacketEvent &) {
            for (auto it = placed_.begin(); it != placed_.end();) {
                if (static_cast<int>(std::floor(it->x / 16.0)) == packet.mChunkX &&
                    static_cast<int>(std::floor(it->z / 16.0)) == packet.mChunkZ) it = placed_.erase(it);
                else ++it;
            }
        });
        onServerPacket<UpdateBlockPacket>([this](UpdateBlockPacket &packet, PacketEvent &event) {
            if (packet.mDataLayer != 0) return;
            const BlockPos key{packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z};
            if (placed_.count(key) == 0) return;
            const auto *state = event.context().blocks().palette().state(packet.mRuntimeId);
            if (state && state->name == "minecraft:air" && support_) {
                packet.mRuntimeId = *support_;
                event.markModified();
            } else placed_.erase(key);
        });
    }

    void onEnable(ModuleContext &context) override {
        reset();
        if (auto *host = context.moduleHost()) {
            const auto other = info().id == "bds_fly" ? "bds_no_fall" : "bds_fly";
            if (auto *module = host->find(other); module && host->isEnabled(*module)) host->setEnabled(*module, false);
        }
    }
    void onDisable(ModuleContext &context) override { restore(context); reset(); }

protected:
    void updatePlatform(ModuleContext &context) {
        const auto &blocks = context.blocks();
        if (dimension_ != blocks.dimension()) { reset(); dimension_ = blocks.dimension(); }
        const auto &player = context.world().player();
        const auto &position = player.position;
        if (player.runtimeId == 0 || player.health <= 0.0f || !std::isfinite(position.x) ||
            !std::isfinite(position.y) || !std::isfinite(position.z) ||
            std::abs(position.x) > 29999998.0f || std::abs(position.z) > 29999998.0f ||
            position.y < -64.0f || position.y > 4096.0f) {
            restore(context);
            return;
        }
        if (!support_) {
            blocks.palette().forEachState([this](uint32_t id, const BlockState &state) {
                if (!support_ && state.name == "minecraft:invisible_bedrock") support_ = id;
            });
        }
        if (!support_) { restore(context); return; }
        const int x = static_cast<int>(std::floor(position.x));
        const int z = static_cast<int>(std::floor(position.z));
        const int y = std::max(-64, static_cast<int>(std::floor(static_cast<double>(position.y) - 1.62 + 0.01)) - 1);
        std::set<BlockPos> wanted;
        const auto range = blocks.heightRange(blocks.dimension());
        if (y >= range.minimumY() && y <= range.maximumY()) {
            for (int dx = -1; dx <= 1; ++dx) {
                for (int dz = -1; dz <= 1; ++dz) {
                    const auto block = blocks.blockAt(x + dx, y, z + dz);
                    if (block.found() && block.state->name == "minecraft:air") wanted.insert({x + dx, y, z + dz});
                }
            }
        }
        for (auto it = placed_.begin(); it != placed_.end();) {
            if (wanted.count(*it) == 0) { restoreBlock(context, *it); it = placed_.erase(it); }
            else ++it;
        }
        const bool refresh = revision_ != blocks.revision();
        for (const auto &key : wanted) {
            if (placed_.insert(key).second || refresh) send(context, key, *support_);
        }
        revision_ = blocks.revision();
    }

    static void send(ModuleContext &context, const BlockPos &key, uint32_t id) {
        UpdateBlockPacket packet;
        packet.mBlockPosition = {key.x, key.y, key.z};
        packet.mRuntimeId = id;
        packet.mFlags = UpdateBlockPacket::AllPriority;
        packet.mDataLayer = 0;
        context.sendToPlayer(packet);
    }
    static void restoreBlock(ModuleContext &context, const BlockPos &key) {
        const auto id = context.blocks().networkId(key.x, key.y, key.z);
        if (id) send(context, key, *id);
    }
    void restore(ModuleContext &context) {
        for (const auto &key : placed_) restoreBlock(context, key);
        placed_.clear();
    }
    virtual void reset() { placed_.clear(); support_.reset(); dimension_ = -1; revision_ = 0; }

    std::set<BlockPos> placed_;
    std::optional<uint32_t> support_;
    int dimension_ = -1;
    uint64_t revision_ = 0;
};

}
}
