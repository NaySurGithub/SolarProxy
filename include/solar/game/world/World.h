#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/PlayerState.h"

#include "Network/Client/ClientConnectionRequest.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Protocol/Types/PlayerAbilityData.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

class AddActorPacket;
class AddItemActorPacket;
class AddPlayerPacket;
class ChangeDimensionPacket;
class LevelEventPacket;
class MobEffectPacket;
class MoveActorAbsolutePacket;
class MoveActorDeltaPacket;
class MovePlayerPacket;
class PlayerAuthInputPacket;
class RemoveActorPacket;
class RespawnPacket;
class SetActorDataPacket;
class SetActorMotionPacket;
class EntityDataMap;
class SetPlayerGameTypePacket;
class StartGamePacket;
class UpdateAttributesPacket;

namespace solar {

struct Weather {
    static constexpr int32_t kStartRaining = 3001;
    static constexpr int32_t kStartThunderstorm = 3002;
    static constexpr int32_t kStopRaining = 3003;
    static constexpr int32_t kStopThunderstorm = 3004;

    std::optional<int32_t> rain;
    std::optional<int32_t> thunder;
};

class World {
public:
    explicit World(const ClientIdentityData &identity);

    static bool observes(PacketDirection direction, MinecraftPacketIds id);
    void observe(PacketDirection direction, const Packet &packet);
    void setPlayerPosition(const Vector3f &position);

    const PlayerState &player() const;
    const std::optional<PlayerAbilityData> &abilities() const;
    const std::optional<PlayerListPacket::Entry> &selfListEntry() const;
    const std::vector<PlayerListPacket::Entry> &listEntries() const;
    const Weather &weather() const;
    const std::unordered_map<uint64_t, Entity> &entities() const;
    const Entity *entity(uint64_t runtimeId) const;
    const Entity *entityByUniqueId(int64_t uniqueId) const;
    std::vector<const Entity *> nearby(float radius, const std::function<bool(const Entity &)> &filter = {}) const;
    const Entity *nearest(float radius, const std::function<bool(const Entity &)> &filter = {}) const;

private:
    void startGame(const StartGamePacket &packet);
    void authInput(const PlayerAuthInputPacket &packet);
    void trackFall(const PlayerAuthInputPacket &packet);
    void playerList(const PlayerListPacket &packet);
    void playerSkin(const PlayerSkinPacket &packet);
    void movePlayer(const MovePlayerPacket &packet);
    void addPlayer(const AddPlayerPacket &packet);
    void addActor(const AddActorPacket &packet);
    void addItem(const AddItemActorPacket &packet);
    void removeActor(const RemoveActorPacket &packet);
    void moveAbsolute(const MoveActorAbsolutePacket &packet);
    void moveDelta(const MoveActorDeltaPacket &packet);
    void setMotion(const SetActorMotionPacket &packet);
    void setData(const SetActorDataPacket &packet);
    static void applyMetadata(Entity &entity, const EntityDataMap &metadata);
    void changeDimension(const ChangeDimensionPacket &packet);
    void respawn(const RespawnPacket &packet);
    void setGameType(const SetPlayerGameTypePacket &packet);
    void updateAttributes(const UpdateAttributesPacket &packet);
    void mobEffect(const MobEffectPacket &packet);
    void levelEvent(const LevelEventPacket &packet);
    void track(Entity entity);
    void clearEntities();
    Entity *mutableEntity(uint64_t runtimeId);

    PlayerState player_;
    std::optional<PlayerAbilityData> abilities_;
    std::optional<PlayerListPacket::Entry> selfListEntry_;
    std::vector<PlayerListPacket::Entry> listEntries_;
    Weather weather_;
    std::unordered_map<uint64_t, Entity> entities_;
    std::unordered_map<int64_t, uint64_t> runtimeByUnique_;
};

}
