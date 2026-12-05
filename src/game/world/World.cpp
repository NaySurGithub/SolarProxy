#include "solar/game/world/World.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AddItemActorPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/MoveActorDeltaPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/UpdateAbilitiesPacket.h"
#include "Protocol/Packets/UpdatePlayerGameTypePacket.h"
#include "Protocol/Packets/UpdateClientInputLocksPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <algorithm>
#include <cmath>

namespace solar {
namespace {

const std::string kPlayerIdentifier = "minecraft:player";
const std::string kItemIdentifier = "minecraft:item";
const std::string kHealthAttribute = "minecraft:health";
const std::string kHungerAttribute = "minecraft:player.hunger";
constexpr float kWeatherScale = 65535.0f;

std::optional<int32_t> weatherLevel(float level) {
    if (!(level > 0.0f)) {
        return std::nullopt;
    }
    return static_cast<int32_t>(std::min(level, 1.0f) * kWeatherScale);
}

template <class PacketType> const PacketType &as(const Packet &packet) {
    return static_cast<const PacketType &>(packet);
}

}

World::World(const ClientIdentityData &identity) {
    player_.name = identity.mDisplayName;
    player_.xuid = identity.mXuid;
}

bool World::observes(PacketDirection direction, MinecraftPacketIds id) {
    if (direction == PacketDirection::ClientToServer) {
        return id == MinecraftPacketIds::PlayerAuthInput;
    }
    switch (id) {
    case MinecraftPacketIds::StartGame:
    case MinecraftPacketIds::MovePlayer:
    case MinecraftPacketIds::AddPlayer:
    case MinecraftPacketIds::AddActor:
    case MinecraftPacketIds::AddItemActor:
    case MinecraftPacketIds::RemoveActor:
    case MinecraftPacketIds::MoveActorAbsolute:
    case MinecraftPacketIds::MoveActorDelta:
    case MinecraftPacketIds::SetActorMotion:
    case MinecraftPacketIds::SetActorData:
    case MinecraftPacketIds::ChangeDimension:
    case MinecraftPacketIds::Respawn:
    case MinecraftPacketIds::SetPlayerGameType:
    case MinecraftPacketIds::UpdatePlayerGameType:
    case MinecraftPacketIds::UpdateAttributes:
    case MinecraftPacketIds::MobEffect:
    case MinecraftPacketIds::LevelEvent:
    case MinecraftPacketIds::UpdateAbilities:
    case MinecraftPacketIds::PlayerList:
    case MinecraftPacketIds::PlayerSkin:
    case MinecraftPacketIds::UpdateClientInputLocks:
        return true;
    default:
        return false;
    }
}

void World::observe(PacketDirection direction, const Packet &packet) {
    if (direction == PacketDirection::ClientToServer) {
        if (packet.getId() == MinecraftPacketIds::PlayerAuthInput) {
            authInput(as<PlayerAuthInputPacket>(packet));
        }
        return;
    }
    switch (packet.getId()) {
    case MinecraftPacketIds::StartGame:
        startGame(as<StartGamePacket>(packet));
        break;
    case MinecraftPacketIds::MovePlayer:
        movePlayer(as<MovePlayerPacket>(packet));
        break;
    case MinecraftPacketIds::AddPlayer:
        addPlayer(as<AddPlayerPacket>(packet));
        break;
    case MinecraftPacketIds::AddActor:
        addActor(as<AddActorPacket>(packet));
        break;
    case MinecraftPacketIds::AddItemActor:
        addItem(as<AddItemActorPacket>(packet));
        break;
    case MinecraftPacketIds::RemoveActor:
        removeActor(as<RemoveActorPacket>(packet));
        break;
    case MinecraftPacketIds::MoveActorAbsolute:
        moveAbsolute(as<MoveActorAbsolutePacket>(packet));
        break;
    case MinecraftPacketIds::MoveActorDelta:
        moveDelta(as<MoveActorDeltaPacket>(packet));
        break;
    case MinecraftPacketIds::SetActorMotion:
        setMotion(as<SetActorMotionPacket>(packet));
        break;
    case MinecraftPacketIds::SetActorData:
        setData(as<SetActorDataPacket>(packet));
        break;
    case MinecraftPacketIds::ChangeDimension:
        changeDimension(as<ChangeDimensionPacket>(packet));
        break;
    case MinecraftPacketIds::Respawn:
        respawn(as<RespawnPacket>(packet));
        break;
    case MinecraftPacketIds::SetPlayerGameType:
        setGameType(as<SetPlayerGameTypePacket>(packet));
        break;
    case MinecraftPacketIds::UpdatePlayerGameType: {
        const auto &update = as<UpdatePlayerGameTypePacket>(packet);
        if (update.mActorId == player_.uniqueId) {
            player_.gameMode = static_cast<int>(update.mGameType);
        }
        break;
    }
    case MinecraftPacketIds::UpdateAttributes:
        updateAttributes(as<UpdateAttributesPacket>(packet));
        break;
    case MinecraftPacketIds::MobEffect:
        mobEffect(as<MobEffectPacket>(packet));
        break;
    case MinecraftPacketIds::LevelEvent:
        levelEvent(as<LevelEventPacket>(packet));
        break;
    case MinecraftPacketIds::UpdateAbilities:
        abilities_ = as<UpdateAbilitiesPacket>(packet).mAbilities;
        break;
    case MinecraftPacketIds::PlayerList:
        playerList(as<PlayerListPacket>(packet));
        break;
    case MinecraftPacketIds::PlayerSkin:
        playerSkin(as<PlayerSkinPacket>(packet));
        break;
    case MinecraftPacketIds::UpdateClientInputLocks:
        player_.inputLocks = as<UpdateClientInputLocksPacket>(packet).mLockComponentData;
        break;
    default:
        break;
    }
}

void World::setPlayerPosition(const Vector3f &position) {
    player_.position = position;
}

const std::optional<PlayerAbilityData> &World::abilities() const {
    return abilities_;
}

const std::optional<PlayerListPacket::Entry> &World::selfListEntry() const {
    return selfListEntry_;
}

const std::vector<PlayerListPacket::Entry> &World::listEntries() const {
    return listEntries_;
}

void World::playerList(const PlayerListPacket &packet) {
    for (const auto &entry : packet.mEntries) {
        listEntries_.erase(std::remove_if(listEntries_.begin(), listEntries_.end(),
                                          [&](const auto &known) { return known.mUuid == entry.mUuid; }),
                           listEntries_.end());
        if (entry.mAction != PlayerListPacket::Action::Add) {
            continue;
        }
        listEntries_.push_back(entry);
        if (entry.mName == player_.name) {
            selfListEntry_ = entry;
        }
    }
}

void World::playerSkin(const PlayerSkinPacket &packet) {
    for (auto &entry : listEntries_) {
        if (entry.mUuid == packet.mUuid) {
            entry.mSkin = packet.mSkin;
        }
    }
}

const PlayerState &World::player() const {
    return player_;
}

const Weather &World::weather() const {
    return weather_;
}

const std::unordered_map<uint64_t, Entity> &World::entities() const {
    return entities_;
}

const Entity *World::entity(uint64_t runtimeId) const {
    const auto found = entities_.find(runtimeId);
    return found == entities_.end() ? nullptr : &found->second;
}

const Entity *World::entityByUniqueId(int64_t uniqueId) const {
    const auto found = runtimeByUnique_.find(uniqueId);
    return found == runtimeByUnique_.end() ? nullptr : entity(found->second);
}

Entity *World::mutableEntity(uint64_t runtimeId) {
    const auto found = entities_.find(runtimeId);
    return found == entities_.end() ? nullptr : &found->second;
}

std::vector<const Entity *> World::nearby(float radius, const std::function<bool(const Entity &)> &filter) const {
    std::vector<std::pair<float, const Entity *>> matches;
    const auto origin = player_.feetPosition();
    for (const auto &[runtimeId, entity] : entities_) {
        const float range = distance(origin, entity.feetPosition());
        if (range <= radius && (!filter || filter(entity))) {
            matches.emplace_back(range, &entity);
        }
    }
    std::sort(matches.begin(), matches.end(), [](const auto &left, const auto &right) {
        return left.first < right.first;
    });
    std::vector<const Entity *> result;
    result.reserve(matches.size());
    for (const auto &match : matches) {
        result.push_back(match.second);
    }
    return result;
}

const Entity *World::nearest(float radius, const std::function<bool(const Entity &)> &filter) const {
    const auto matches = nearby(radius, filter);
    return matches.empty() ? nullptr : matches.front();
}

void World::track(Entity entity) {
    if (entity.runtimeId == player_.runtimeId) {
        return;
    }
    if (entity.uniqueId != 0) {
        runtimeByUnique_[entity.uniqueId] = entity.runtimeId;
    }
    entities_[entity.runtimeId] = std::move(entity);
}

void World::clearEntities() {
    entities_.clear();
    runtimeByUnique_.clear();
}

void World::startGame(const StartGamePacket &packet) {
    clearEntities();
    player_.runtimeId = packet.mRuntimeActorId;
    player_.uniqueId = packet.mUniqueActorId;
    player_.position = packet.mPlayerPosition;
    player_.pitch = packet.mRotation.x;
    player_.yaw = packet.mRotation.y;
    player_.dimensionId = packet.mDimensionId;
    player_.gameMode = static_cast<int>(packet.mPlayerGameType);
    player_.effects.clear();
    player_.initialized = true;
    player_.serverBlockBreaking = packet.mServerAuthoritativeBlockBreaking;
    weather_.rain = weatherLevel(packet.mRainLevel);
    weather_.thunder = weatherLevel(packet.mLightningLevel);
}

void World::levelEvent(const LevelEventPacket &packet) {
    switch (packet.mEventId) {
    case Weather::kStartRaining:
        weather_.rain = packet.mData;
        break;
    case Weather::kStartThunderstorm:
        weather_.thunder = packet.mData;
        break;
    case Weather::kStopRaining:
        weather_.rain.reset();
        break;
    case Weather::kStopThunderstorm:
        weather_.thunder.reset();
        break;
    default:
        break;
    }
}

void World::authInput(const PlayerAuthInputPacket &packet) {
    for (auto &[id, effect] : player_.effects) {
        if (effect.durationTicks > 0) --effect.durationTicks;
    }
    trackFall(packet);
    player_.inputFlags = packet.mInputData;
    player_.position = packet.mPosition;
    player_.pitch = packet.mRotation.x;
    player_.yaw = packet.mRotation.y;
    player_.headYaw = packet.mRotation.z;
    player_.velocity = packet.mDelta;
    player_.tick = packet.mTick;
    if (packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StartGliding))) {
        player_.gliding = true;
    }
    if (packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StopGliding))) {
        player_.gliding = false;
    }
    player_.onGround = !packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::Jumping)) &&
                       packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::VerticalCollision)) &&
                       packet.mDelta.y <= 0.0f;
}

void World::trackFall(const PlayerAuthInputPacket &packet) {
    const double deltaY = static_cast<double>(packet.mPosition.y) - player_.position.y;
    const double inputDeltaY = packet.mDelta.y;
    const double fallStep = std::max(0.0, std::max(-deltaY, -inputDeltaY));
    const bool collided = packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::VerticalCollision));
    const bool landed = collided || (player_.airborne && player_.lastDeltaY < -0.001 && std::abs(deltaY) < 0.02 &&
                                     std::abs(inputDeltaY) < 0.02);
    const bool supporting = !player_.airborne && std::abs(deltaY) < 0.02 && std::abs(inputDeltaY) < 0.02;
    if (landed || supporting) {
        player_.fallDistance = 0.0;
        player_.airborne = false;
    } else if (deltaY > 0.001 || inputDeltaY > 0.001) {
        player_.airborne = true;
        player_.fallDistance = 0.0;
    } else if (fallStep > 0.0) {
        player_.airborne = true;
        player_.fallDistance += fallStep;
    }
    player_.lastDeltaY = inputDeltaY;
}

void World::movePlayer(const MovePlayerPacket &packet) {
    if (static_cast<uint64_t>(packet.mRuntimeActorId) == player_.runtimeId) {
        player_.position = packet.mPosition;
        player_.pitch = packet.mRotation.x;
        player_.yaw = packet.mRotation.y;
        player_.headYaw = packet.mRotation.z;
        player_.onGround = packet.mOnGround;
        return;
    }
    if (auto *entity = mutableEntity(static_cast<uint64_t>(packet.mRuntimeActorId))) {
        entity->position = packet.mPosition;
        entity->pitch = packet.mRotation.x;
        entity->yaw = packet.mRotation.y;
        entity->headYaw = packet.mRotation.z;
        entity->onGround = packet.mOnGround;
    }
}

void World::addPlayer(const AddPlayerPacket &packet) {
    Entity entity;
    entity.runtimeId = static_cast<uint64_t>(packet.mRuntimeActorId);
    entity.uniqueId = packet.mAbilities.mUniqueActorId;
    entity.kind = EntityKind::Player;
    entity.identifier = kPlayerIdentifier;
    entity.name = packet.mUsername;
    entity.nameTag = packet.mUsername;
    applyMetadata(entity, packet.mMetadata);
    entity.position = packet.mPosition;
    entity.velocity = packet.mMotion;
    entity.pitch = packet.mRotation.x;
    entity.yaw = packet.mRotation.y;
    entity.headYaw = packet.mRotation.z;
    track(std::move(entity));
}

void World::addActor(const AddActorPacket &packet) {
    Entity entity;
    entity.runtimeId = static_cast<uint64_t>(packet.mRuntimeActorId);
    entity.uniqueId = packet.mUniqueActorId;
    entity.kind = EntityKind::Actor;
    entity.identifier = packet.mIdentifier;
    applyMetadata(entity, packet.mMetadata);
    entity.position = packet.mPosition;
    entity.velocity = packet.mMotion;
    entity.pitch = packet.mRotation.x;
    entity.yaw = packet.mRotation.y;
    entity.headYaw = packet.mHeadRotation;
    for (const auto &attribute : packet.mAttributes) {
        if (attribute.mName == kHealthAttribute) {
            entity.health = attribute.mValue;
            entity.maxHealth = attribute.mMaximum;
        }
    }
    track(std::move(entity));
}

void World::addItem(const AddItemActorPacket &packet) {
    Entity entity;
    entity.runtimeId = packet.mRuntimeActorId;
    entity.uniqueId = packet.mUniqueActorId;
    entity.kind = EntityKind::Item;
    entity.identifier = kItemIdentifier;
    if (packet.mItemInHand.mDefinition != nullptr) {
        entity.itemName = packet.mItemInHand.mDefinition->getIdentifier();
    }
    entity.itemCount = packet.mItemInHand.mCount;
    entity.position = packet.mPosition;
    entity.velocity = packet.mMotion;
    track(std::move(entity));
}

void World::removeActor(const RemoveActorPacket &packet) {
    const auto found = runtimeByUnique_.find(packet.mUniqueActorId);
    if (found == runtimeByUnique_.end()) {
        return;
    }
    entities_.erase(found->second);
    runtimeByUnique_.erase(found);
}

void World::moveAbsolute(const MoveActorAbsolutePacket &packet) {
    if (auto *entity = mutableEntity(static_cast<uint64_t>(packet.mRuntimeActorId))) {
        entity->position = packet.mPosition;
        entity->pitch = packet.mRotation.x;
        entity->yaw = packet.mRotation.y;
        entity->headYaw = packet.mRotation.z;
        entity->onGround = packet.mOnGround;
    }
}

void World::moveDelta(const MoveActorDeltaPacket &packet) {
    auto *entity = mutableEntity(packet.mRuntimeActorId);
    if (entity == nullptr) {
        return;
    }
    if (packet.mHasX) {
        entity->position.x = packet.mX;
    }
    if (packet.mHasY) {
        entity->position.y = packet.mY;
    }
    if (packet.mHasZ) {
        entity->position.z = packet.mZ;
    }
    if (packet.mHasPitch) {
        entity->pitch = packet.mPitch;
    }
    if (packet.mHasYaw) {
        entity->yaw = packet.mYaw;
    }
    if (packet.mHasHeadYaw) {
        entity->headYaw = packet.mHeadYaw;
    }
    entity->onGround = packet.mOnGround;
}

void World::setMotion(const SetActorMotionPacket &packet) {
    if (packet.mRuntimeActorId == player_.runtimeId) {
        player_.velocity = packet.mMotion;
        return;
    }
    if (auto *entity = mutableEntity(packet.mRuntimeActorId)) {
        entity->velocity = packet.mMotion;
    }
}

void World::setData(const SetActorDataPacket &packet) {
    if (static_cast<uint64_t>(packet.mRuntimeActorId) == player_.runtimeId) {
        for (const auto &entry : packet.mMetadata.mEntries) {
            if (entry.mId == kEntityNameKey && entry.mFormat == EntityDataFormat::String) {
                player_.serverNameTag = entry.mStringValue;
            }
        }
        return;
    }
    if (auto *entity = mutableEntity(static_cast<uint64_t>(packet.mRuntimeActorId))) {
        applyMetadata(*entity, packet.mMetadata);
    }
}

void World::applyMetadata(Entity &entity, const EntityDataMap &metadata) {
    for (const auto &entry : metadata.mEntries) {
        if (entry.mId == kEntityFlagsKey && entry.mFormat == EntityDataFormat::Long) {
            entity.flags = entry.mLongValue;
        } else if (entry.mId == kEntityFlagsTwoKey && entry.mFormat == EntityDataFormat::Long) {
            entity.flagsTwo = entry.mLongValue;
        } else if (entry.mId == kEntityOwnerKey && entry.mFormat == EntityDataFormat::Long) {
            entity.ownerUniqueId = entry.mLongValue;
        } else if (entry.mId == kEntityNameKey && entry.mFormat == EntityDataFormat::String) {
            entity.nameTag = entry.mStringValue;
        } else if (entry.mId == kEntityWidthKey && entry.mFormat == EntityDataFormat::Float &&
                   entry.mFloatValue > 0.0f) {
            entity.width = entry.mFloatValue;
        } else if (entry.mId == kEntityHeightKey && entry.mFormat == EntityDataFormat::Float && entry.mFloatValue > 0.0f) {
            entity.height = entry.mFloatValue;
        }
    }
}

void World::changeDimension(const ChangeDimensionPacket &packet) {
    clearEntities();
    player_.dimensionId = packet.mDimension;
    player_.position = packet.mPosition;
}

void World::respawn(const RespawnPacket &packet) {
    if (packet.mState != RespawnPacket::State::ServerReady) {
        return;
    }
    if (packet.mRuntimeActorId == player_.runtimeId || packet.mRuntimeActorId == 0) {
        player_.position = packet.mPosition;
    }
}

void World::setGameType(const SetPlayerGameTypePacket &packet) {
    player_.gameMode = packet.mGamemode;
}

void World::updateAttributes(const UpdateAttributesPacket &packet) {
    const auto runtimeId = static_cast<uint64_t>(packet.mRuntimeActorId);
    if (runtimeId == player_.runtimeId) {
        for (const auto &attribute : packet.mAttributes) {
            player_.attributes[attribute.mName] = attribute.mValue;
            if (attribute.mName == kHealthAttribute) {
                player_.health = attribute.mValue;
                player_.maxHealth = attribute.mMaximum;
            } else if (attribute.mName == kHungerAttribute) {
                player_.hunger = attribute.mValue;
            }
        }
        return;
    }
    auto *entity = mutableEntity(runtimeId);
    if (entity == nullptr) {
        return;
    }
    for (const auto &attribute : packet.mAttributes) {
        if (attribute.mName == kHealthAttribute) {
            entity->health = attribute.mValue;
            entity->maxHealth = attribute.mMaximum;
        }
    }
}

void World::mobEffect(const MobEffectPacket &packet) {
    if (packet.mRuntimeActorId != player_.runtimeId) {
        return;
    }
    if (packet.mEvent == MobEffectPacket::Event::Remove) {
        player_.effects.erase(packet.mEffectId);
        return;
    }
    if (packet.mEvent == MobEffectPacket::Event::Add || packet.mEvent == MobEffectPacket::Event::Modify) {
        player_.effects[packet.mEffectId] = {packet.mAmplifier, packet.mDuration, packet.mParticles, packet.mAmbient};
    }
}

}
