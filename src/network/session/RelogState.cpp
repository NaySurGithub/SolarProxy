#include "solar/network/session/RelogState.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/ActorPickRequestPacket.h"
#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AddItemActorPacket.h"
#include "Protocol/Packets/AddPaintingPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/AddVolumeEntityPacket.h"
#include "Protocol/Packets/AdventureSettingsPacket.h"
#include "Protocol/Packets/AgentAnimationPacket.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/BossEventPacket.h"
#include "Protocol/Packets/CameraPacket.h"
#include "Protocol/Packets/ChangeMobPropertyPacket.h"
#include "Protocol/Packets/ClientMovementPredictionSyncPacket.h"
#include "Protocol/Packets/ClientboundCloseFormPacket.h"
#include "Protocol/Packets/CommandBlockUpdatePacket.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/ContainerOpenPacket.h"
#include "Protocol/Packets/CorrectPlayerMovePredictionPacket.h"
#include "Protocol/Packets/CreatePhotoPacket.h"
#include "Protocol/Packets/DebugInfoPacket.h"
#include "Protocol/Packets/EmoteListPacket.h"
#include "Protocol/Packets/EmotePacket.h"
#include "Protocol/Packets/InteractPacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/MobArmorEquipmentPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/MotionPredictionHintsPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/MoveActorDeltaPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/MovementEffectPacket.h"
#include "Protocol/Packets/NpcRequestPacket.h"
#include "Protocol/Packets/PhotoTransferPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/PlayerLocationPacket.h"
#include "Protocol/Packets/PlayerUpdateEntityOverridesPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/RemoveObjectivePacket.h"
#include "Protocol/Packets/RemoveVolumeEntityPacket.h"
#include "Protocol/Packets/RequestPermissionsPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/ServerboundLoadingScreenPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/SetDisplayObjectivePacket.h"
#include "Protocol/Packets/SetLocalPlayerAsInitializedPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/ShowCreditsPacket.h"
#include "Protocol/Packets/SpawnParticleEffectPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/TakeItemActorPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"
#include "Protocol/Packets/UpdateEquipPacket.h"
#include "Protocol/Packets/UpdatePlayerGameTypePacket.h"
#include "Protocol/Packets/UpdateTradePacket.h"

#include <type_traits>

namespace solar {
namespace {

constexpr int kInventoryWindow = 0;
constexpr int kOffhandWindow = 119;
constexpr int kArmorWindow = 120;
constexpr size_t kInventorySlots = 36;
constexpr size_t kArmorSlots = 4;

template <class PacketType> PacketType &as(Packet &packet) {
    return static_cast<PacketType &>(packet);
}

template <class PacketType> const PacketType &as(const Packet &packet) {
    return static_cast<const PacketType &>(packet);
}

template <class Value> void subtractTick(Value &tick, uint64_t offset) {
    const auto value = static_cast<uint64_t>(tick);
    tick = static_cast<Value>(value >= offset ? value - offset : 0);
}

template <class Value> void addTick(Value &tick, uint64_t offset) {
    tick = static_cast<Value>(static_cast<uint64_t>(tick) + offset);
}

template <class Visitor> bool visitTick(Packet &packet, Visitor &&visit) {
    switch (packet.getId()) {
    case PlayerAuthInputPacket::ID:
        visit(as<PlayerAuthInputPacket>(packet).mTick);
        return true;
    case MovePlayerPacket::ID:
        visit(as<MovePlayerPacket>(packet).mTick);
        return true;
    case CorrectPlayerMovePredictionPacket::ID:
        visit(as<CorrectPlayerMovePredictionPacket>(packet).mTick);
        return true;
    case SetActorDataPacket::ID:
        visit(as<SetActorDataPacket>(packet).mTick);
        return true;
    case SetActorMotionPacket::ID:
        visit(as<SetActorMotionPacket>(packet).mTick);
        return true;
    case UpdateAttributesPacket::ID:
        visit(as<UpdateAttributesPacket>(packet).mTick);
        return true;
    case MobEffectPacket::ID:
        visit(as<MobEffectPacket>(packet).mTick);
        return true;
    case MovementEffectPacket::ID:
        visit(as<MovementEffectPacket>(packet).mTick);
        return true;
    case UpdatePlayerGameTypePacket::ID:
        visit(as<UpdatePlayerGameTypePacket>(packet).mTick);
        return true;
    default:
        return false;
    }
}

bool hasTick(MinecraftPacketIds id) {
    switch (id) {
    case PlayerAuthInputPacket::ID:
    case MovePlayerPacket::ID:
    case CorrectPlayerMovePredictionPacket::ID:
    case SetActorDataPacket::ID:
    case SetActorMotionPacket::ID:
    case UpdateAttributesPacket::ID:
    case MobEffectPacket::ID:
    case MovementEffectPacket::ID:
    case UpdatePlayerGameTypePacket::ID:
        return true;
    default:
        return false;
    }
}

bool hasEntityIds(MinecraftPacketIds id) {
    switch (id) {
    case ActorEventPacket::ID:
    case ActorPickRequestPacket::ID:
    case AddActorPacket::ID:
    case AddItemActorPacket::ID:
    case AddPaintingPacket::ID:
    case AddPlayerPacket::ID:
    case AdventureSettingsPacket::ID:
    case AgentAnimationPacket::ID:
    case AnimatePacket::ID:
    case BossEventPacket::ID:
    case CameraPacket::ID:
    case ChangeMobPropertyPacket::ID:
    case ClientMovementPredictionSyncPacket::ID:
    case CommandBlockUpdatePacket::ID:
    case ContainerOpenPacket::ID:
    case CreatePhotoPacket::ID:
    case DebugInfoPacket::ID:
    case EmotePacket::ID:
    case EmoteListPacket::ID:
    case InteractPacket::ID:
    case LevelSoundEventPacket::ID:
    case MobArmorEquipmentPacket::ID:
    case MobEffectPacket::ID:
    case MobEquipmentPacket::ID:
    case MotionPredictionHintsPacket::ID:
    case MoveActorAbsolutePacket::ID:
    case MoveActorDeltaPacket::ID:
    case MovePlayerPacket::ID:
    case MovementEffectPacket::ID:
    case NpcRequestPacket::ID:
    case PhotoTransferPacket::ID:
    case PlayerActionPacket::ID:
    case PlayerLocationPacket::ID:
    case PlayerUpdateEntityOverridesPacket::ID:
    case RemoveActorPacket::ID:
    case RequestPermissionsPacket::ID:
    case RespawnPacket::ID:
    case SetActorDataPacket::ID:
    case SetActorMotionPacket::ID:
    case SetLocalPlayerAsInitializedPacket::ID:
    case ShowCreditsPacket::ID:
    case SpawnParticleEffectPacket::ID:
    case StartGamePacket::ID:
    case TakeItemActorPacket::ID:
    case UpdateAttributesPacket::ID:
    case UpdateEquipPacket::ID:
    case UpdatePlayerGameTypePacket::ID:
    case UpdateTradePacket::ID:
        return true;
    default:
        return false;
    }
}

std::shared_ptr<Packet> emptyInventory(int window, size_t slots, ContainerSlotType container) {
    auto packet = std::make_shared<InventoryContentPacket>();
    packet->mContainerId = window;
    packet->mContents.assign(slots, ItemStack::air());
    packet->mContainerNameData.mContainer = container;
    packet->mStorageItem = ItemStack::air();
    return packet;
}

}

bool RelogState::observes(MinecraftPacketIds id) {
    switch (id) {
    case AddActorPacket::ID:
    case AddItemActorPacket::ID:
    case AddPaintingPacket::ID:
    case AddPlayerPacket::ID:
    case RemoveActorPacket::ID:
    case PlayerListPacket::ID:
    case MobEffectPacket::ID:
    case ContainerOpenPacket::ID:
    case ContainerClosePacket::ID:
    case SetDisplayObjectivePacket::ID:
    case RemoveObjectivePacket::ID:
    case AddVolumeEntityPacket::ID:
    case RemoveVolumeEntityPacket::ID:
    case BossEventPacket::ID:
        return true;
    default:
        return false;
    }
}

void RelogState::observe(const Packet &packet, uint64_t selfRuntime, int64_t selfUnique) {
    switch (packet.getId()) {
    case AddActorPacket::ID:
        actors_.insert(as<AddActorPacket>(packet).mUniqueActorId);
        break;
    case AddItemActorPacket::ID:
        actors_.insert(as<AddItemActorPacket>(packet).mUniqueActorId);
        break;
    case AddPaintingPacket::ID:
        actors_.insert(as<AddPaintingPacket>(packet).mUniqueActorId);
        break;
    case AddPlayerPacket::ID: {
        const auto &player = as<AddPlayerPacket>(packet);
        const auto key = player.mUuid.toString();
        int64_t unique = player.mAbilities.mUniqueActorId;
        if (unique == 0) {
            const auto found = players_.find(key);
            unique = found == players_.end() ? 0 : found->second.second;
        }
        if (unique != 0) {
            actors_.insert(unique);
            players_[key] = {player.mUuid, unique};
        }
        break;
    }
    case RemoveActorPacket::ID:
        actors_.erase(as<RemoveActorPacket>(packet).mUniqueActorId);
        break;
    case PlayerListPacket::ID:
        for (const auto &entry : as<PlayerListPacket>(packet).mEntries) {
            const auto key = entry.mUuid.toString();
            if (entry.mAction == PlayerListPacket::Action::Remove) {
                players_.erase(key);
                continue;
            }
            players_[key] = {entry.mUuid, entry.mActorId};
            if (entry.mActorId == selfUnique) {
                selfUuid_ = entry.mUuid;
            }
        }
        break;
    case MobEffectPacket::ID: {
        const auto &effect = as<MobEffectPacket>(packet);
        if (effect.mRuntimeActorId != selfRuntime) {
            break;
        }
        if (effect.mEvent == MobEffectPacket::Event::Remove) {
            effects_.erase(effect.mEffectId);
        } else {
            effects_.insert(effect.mEffectId);
        }
        break;
    }
    case ContainerOpenPacket::ID: {
        const auto &open = as<ContainerOpenPacket>(packet);
        container_ = {true, open.mWindowId, open.mType};
        break;
    }
    case ContainerClosePacket::ID:
        if (container_.open && as<ContainerClosePacket>(packet).mWindowId == container_.windowId) {
            container_.open = false;
        }
        break;
    case SetDisplayObjectivePacket::ID: {
        const auto &objective = as<SetDisplayObjectivePacket>(packet);
        if (!objective.mObjectiveId.empty()) {
            objectives_.insert(objective.mObjectiveId);
        }
        break;
    }
    case RemoveObjectivePacket::ID:
        objectives_.erase(as<RemoveObjectivePacket>(packet).mObjectiveId);
        break;
    case AddVolumeEntityPacket::ID: {
        const auto &volume = as<AddVolumeEntityPacket>(packet);
        volumes_[volume.mId] = volume.mDimension;
        break;
    }
    case RemoveVolumeEntityPacket::ID:
        volumes_.erase(as<RemoveVolumeEntityPacket>(packet).mId);
        break;
    case BossEventPacket::ID: {
        const auto &boss = as<BossEventPacket>(packet);
        if (boss.mAction == BossEventPacket::Action::Remove || boss.mAction == BossEventPacket::Action::UnregisterPlayer) {
            bossBars_.erase(boss.mBossUniqueActorId);
        } else {
            bossBars_.insert(boss.mBossUniqueActorId);
        }
        break;
    }
    default:
        break;
    }
}

std::vector<std::shared_ptr<Packet>> RelogState::clearPackets(uint64_t selfRuntime, int64_t selfUnique) {
    std::vector<std::shared_ptr<Packet>> packets;
    for (const auto &name : objectives_) {
        auto remove = std::make_shared<RemoveObjectivePacket>();
        remove->mObjectiveId = name;
        packets.push_back(remove);
    }
    for (const auto unique : actors_) {
        if (unique == selfUnique) {
            continue;
        }
        auto remove = std::make_shared<RemoveActorPacket>();
        remove->mUniqueActorId = unique;
        packets.push_back(remove);
    }
    auto list = std::make_shared<PlayerListPacket>();
    for (const auto &[key, player] : players_) {
        if (player.first == selfUuid_) {
            continue;
        }
        PlayerListPacket::Entry entry(player.first);
        entry.mAction = PlayerListPacket::Action::Remove;
        list->mEntries.push_back(entry);
    }
    if (!list->mEntries.empty()) {
        packets.push_back(list);
    }
    for (const auto unique : bossBars_) {
        auto boss = std::make_shared<BossEventPacket>();
        boss->mBossUniqueActorId = unique;
        boss->mAction = BossEventPacket::Action::Remove;
        packets.push_back(boss);
    }
    for (const auto effect : effects_) {
        auto remove = std::make_shared<MobEffectPacket>();
        remove->mRuntimeActorId = selfRuntime;
        remove->mEffectId = effect;
        remove->mEvent = MobEffectPacket::Event::Remove;
        remove->mAmplifier = 0;
        remove->mParticles = false;
        remove->mDuration = 0;
        remove->mTick = 0;
        remove->mAmbient = false;
        packets.push_back(remove);
    }
    for (const auto &[id, dimension] : volumes_) {
        auto remove = std::make_shared<RemoveVolumeEntityPacket>();
        remove->mId = id;
        remove->mDimension = dimension;
        packets.push_back(remove);
    }
    if (container_.open) {
        auto close = std::make_shared<ContainerClosePacket>();
        close->mWindowId = container_.windowId;
        close->mType = container_.type;
        close->mServerInitiated = true;
        packets.push_back(close);
    }
    auto clear = std::make_shared<SetTitlePacket>();
    clear->mType = SetTitlePacket::Type::Clear;
    clear->mFadeInTime = 0;
    clear->mStayTime = 0;
    clear->mFadeOutTime = 0;
    packets.push_back(clear);
    auto reset = std::make_shared<SetTitlePacket>();
    reset->mType = SetTitlePacket::Type::Reset;
    reset->mFadeInTime = 0;
    reset->mStayTime = 0;
    reset->mFadeOutTime = 0;
    packets.push_back(reset);
    packets.push_back(std::make_shared<ClientboundCloseFormPacket>());
    packets.push_back(emptyInventory(kInventoryWindow, kInventorySlots, ContainerSlotType::HotbarAndInventory));
    packets.push_back(emptyInventory(kArmorWindow, kArmorSlots, ContainerSlotType::Armor));
    packets.push_back(emptyInventory(kOffhandWindow, 1, ContainerSlotType::Offhand));

    std::map<std::string, std::pair<Uuid, int64_t>> kept;
    const auto self = players_.find(selfUuid_.toString());
    if (self != players_.end()) {
        kept.insert(*self);
    }
    objectives_.clear();
    actors_.clear();
    players_ = std::move(kept);
    bossBars_.clear();
    effects_.clear();
    volumes_.clear();
    container_ = {};
    return packets;
}

void RelogState::setIdentitySwap(uint64_t oldRuntime, uint64_t newRuntime, int64_t oldUnique, int64_t newUnique) {
    swapActive_ = oldRuntime != newRuntime || oldUnique != newUnique;
    oldRuntime_ = oldRuntime;
    newRuntime_ = newRuntime;
    oldUnique_ = oldUnique;
    newUnique_ = newUnique;
}

void RelogState::rebaseTicks() {
    tickRebase_ = true;
    tickMapped_ = false;
    tickOffset_ = 0;
}

bool RelogState::translates(MinecraftPacketIds id) const {
    return (swapActive_ && hasEntityIds(id)) || ((tickRebase_ || tickMapped_) && hasTick(id));
}

void RelogState::toServer(Packet &packet) {
    if (tickRebase_ && !tickMapped_ && packet.getId() == PlayerAuthInputPacket::ID) {
        tickOffset_ = static_cast<uint64_t>(as<PlayerAuthInputPacket>(packet).mTick);
        tickMapped_ = true;
    }
    if (tickMapped_) {
        const auto offset = tickOffset_;
        visitTick(packet, [offset](auto &tick) {
            subtractTick(tick, offset);
        });
    }
    if (swapActive_) {
        swapIds(packet);
    }
}

void RelogState::toClient(Packet &packet) {
    if (tickMapped_) {
        const auto offset = tickOffset_;
        visitTick(packet, [offset](auto &tick) {
            addTick(tick, offset);
        });
    }
    if (swapActive_) {
        swapIds(packet);
    }
}

void RelogState::swapRuntime(uint64_t &value) const {
    if (value == oldRuntime_) {
        value = newRuntime_;
    } else if (value == newRuntime_) {
        value = oldRuntime_;
    }
}

void RelogState::swapRuntime(int64_t &value) const {
    auto unsignedValue = static_cast<uint64_t>(value);
    swapRuntime(unsignedValue);
    value = static_cast<int64_t>(unsignedValue);
}

void RelogState::swapUnique(int64_t &value) const {
    if (value == oldUnique_) {
        value = newUnique_;
    } else if (value == newUnique_) {
        value = oldUnique_;
    }
}

void RelogState::swapUnique(uint64_t &value) const {
    auto signedValue = static_cast<int64_t>(value);
    swapUnique(signedValue);
    value = static_cast<uint64_t>(signedValue);
}

void RelogState::swapIds(Packet &packet) {
    switch (packet.getId()) {
    case ActorEventPacket::ID:
        swapRuntime(as<ActorEventPacket>(packet).mRuntimeActorId);
        break;
    case ActorPickRequestPacket::ID:
        swapUnique(as<ActorPickRequestPacket>(packet).mRuntimeActorId);
        break;
    case AddActorPacket::ID:
        swapRuntime(as<AddActorPacket>(packet).mRuntimeActorId);
        swapUnique(as<AddActorPacket>(packet).mUniqueActorId);
        break;
    case AddItemActorPacket::ID:
        swapRuntime(as<AddItemActorPacket>(packet).mRuntimeActorId);
        swapUnique(as<AddItemActorPacket>(packet).mUniqueActorId);
        break;
    case AddPaintingPacket::ID:
        swapRuntime(as<AddPaintingPacket>(packet).mRuntimeActorId);
        swapUnique(as<AddPaintingPacket>(packet).mUniqueActorId);
        break;
    case AddPlayerPacket::ID:
        swapRuntime(as<AddPlayerPacket>(packet).mRuntimeActorId);
        break;
    case AdventureSettingsPacket::ID:
        swapUnique(as<AdventureSettingsPacket>(packet).mUniqueActorId);
        break;
    case AgentAnimationPacket::ID:
        swapRuntime(as<AgentAnimationPacket>(packet).mRuntimeActorId);
        break;
    case AnimatePacket::ID:
        swapRuntime(as<AnimatePacket>(packet).mRuntimeActorId);
        break;
    case BossEventPacket::ID:
        swapUnique(as<BossEventPacket>(packet).mBossUniqueActorId);
        break;
    case CameraPacket::ID:
        swapUnique(as<CameraPacket>(packet).mCameraUniqueActorId);
        swapUnique(as<CameraPacket>(packet).mPlayerUniqueActorId);
        break;
    case ChangeMobPropertyPacket::ID:
        swapUnique(as<ChangeMobPropertyPacket>(packet).mUniqueActorId);
        break;
    case ClientMovementPredictionSyncPacket::ID:
        swapUnique(as<ClientMovementPredictionSyncPacket>(packet).mRuntimeActorId);
        break;
    case CommandBlockUpdatePacket::ID:
        swapRuntime(as<CommandBlockUpdatePacket>(packet).mMinecartRuntimeActorId);
        break;
    case ContainerOpenPacket::ID:
        swapUnique(as<ContainerOpenPacket>(packet).mUniqueActorId);
        break;
    case CreatePhotoPacket::ID:
        swapUnique(as<CreatePhotoPacket>(packet).mId);
        break;
    case DebugInfoPacket::ID:
        swapUnique(as<DebugInfoPacket>(packet).mUniqueActorId);
        break;
    case EmotePacket::ID:
        swapRuntime(as<EmotePacket>(packet).mRuntimeActorId);
        break;
    case EmoteListPacket::ID:
        swapRuntime(as<EmoteListPacket>(packet).mRuntimeActorId);
        break;
    case InteractPacket::ID:
        swapRuntime(as<InteractPacket>(packet).mRuntimeActorId);
        break;
    case LevelSoundEventPacket::ID:
        swapUnique(as<LevelSoundEventPacket>(packet).mActorUniqueId);
        break;
    case MobArmorEquipmentPacket::ID:
        swapRuntime(as<MobArmorEquipmentPacket>(packet).mRuntimeActorId);
        break;
    case MobEffectPacket::ID:
        swapRuntime(as<MobEffectPacket>(packet).mRuntimeActorId);
        break;
    case MobEquipmentPacket::ID:
        swapRuntime(as<MobEquipmentPacket>(packet).mRuntimeActorId);
        break;
    case MotionPredictionHintsPacket::ID:
        swapRuntime(as<MotionPredictionHintsPacket>(packet).mRuntimeActorId);
        break;
    case MoveActorAbsolutePacket::ID:
        swapRuntime(as<MoveActorAbsolutePacket>(packet).mRuntimeActorId);
        break;
    case MoveActorDeltaPacket::ID:
        swapRuntime(as<MoveActorDeltaPacket>(packet).mRuntimeActorId);
        break;
    case MovePlayerPacket::ID:
        swapRuntime(as<MovePlayerPacket>(packet).mRuntimeActorId);
        swapRuntime(as<MovePlayerPacket>(packet).mRidingRuntimeActorId);
        break;
    case MovementEffectPacket::ID:
        swapRuntime(as<MovementEffectPacket>(packet).mActorRuntimeId);
        break;
    case NpcRequestPacket::ID:
        swapRuntime(as<NpcRequestPacket>(packet).mRuntimeActorId);
        break;
    case PhotoTransferPacket::ID:
        swapUnique(as<PhotoTransferPacket>(packet).mOwnerId);
        break;
    case PlayerActionPacket::ID:
        swapRuntime(as<PlayerActionPacket>(packet).mRuntimeActorId);
        break;
    case PlayerLocationPacket::ID:
        swapUnique(as<PlayerLocationPacket>(packet).mTargetActorId);
        break;
    case PlayerUpdateEntityOverridesPacket::ID:
        swapUnique(as<PlayerUpdateEntityOverridesPacket>(packet).mActorUniqueId);
        break;
    case RemoveActorPacket::ID:
        swapUnique(as<RemoveActorPacket>(packet).mUniqueActorId);
        break;
    case RequestPermissionsPacket::ID:
        swapUnique(as<RequestPermissionsPacket>(packet).mUniqueActorId);
        break;
    case RespawnPacket::ID:
        swapRuntime(as<RespawnPacket>(packet).mRuntimeActorId);
        break;
    case SetActorDataPacket::ID:
        swapRuntime(as<SetActorDataPacket>(packet).mRuntimeActorId);
        break;
    case SetActorMotionPacket::ID:
        swapRuntime(as<SetActorMotionPacket>(packet).mRuntimeActorId);
        break;
    case SetLocalPlayerAsInitializedPacket::ID:
        swapRuntime(as<SetLocalPlayerAsInitializedPacket>(packet).mRuntimeActorId);
        break;
    case ShowCreditsPacket::ID:
        swapRuntime(as<ShowCreditsPacket>(packet).mRuntimeActorId);
        break;
    case SpawnParticleEffectPacket::ID:
        swapUnique(as<SpawnParticleEffectPacket>(packet).mUniqueActorId);
        break;
    case StartGamePacket::ID:
        swapRuntime(as<StartGamePacket>(packet).mRuntimeActorId);
        swapUnique(as<StartGamePacket>(packet).mUniqueActorId);
        break;
    case TakeItemActorPacket::ID:
        swapRuntime(as<TakeItemActorPacket>(packet).mItemRuntimeActorId);
        swapRuntime(as<TakeItemActorPacket>(packet).mRuntimeActorId);
        break;
    case UpdateAttributesPacket::ID:
        swapRuntime(as<UpdateAttributesPacket>(packet).mRuntimeActorId);
        break;
    case UpdateEquipPacket::ID:
        swapUnique(as<UpdateEquipPacket>(packet).mUniqueActorId);
        break;
    case UpdatePlayerGameTypePacket::ID:
        swapUnique(as<UpdatePlayerGameTypePacket>(packet).mActorId);
        break;
    case UpdateTradePacket::ID:
        swapUnique(as<UpdateTradePacket>(packet).mTraderUniqueActorId);
        swapUnique(as<UpdateTradePacket>(packet).mPlayerUniqueActorId);
        break;
    default:
        break;
    }
}

uint32_t RelogState::reserveLoadingScreens(uint32_t count) {
    const auto first = nextLoadingId_;
    nextLoadingId_ += count;
    loadingFirst_ = first;
    loadingCount_ = count;
    return first;
}

void RelogState::expectLoadingScreenEnd(uint32_t id) {
    loadingAwaited_ = id;
    loadingEnded_ = false;
}

bool RelogState::consumeLoadingScreen(const ServerboundLoadingScreenPacket &packet) {
    const auto id = static_cast<uint32_t>(packet.mLoadingScreenId);
    if (loadingCount_ == 0 || !packet.mHasLoadingScreenId || id - loadingFirst_ >= loadingCount_) {
        return false;
    }
    if (packet.mType == ServerboundLoadingScreenPacket::Type::EndLoadingScreen && id == loadingAwaited_) {
        loadingEnded_ = true;
    }
    return true;
}

bool RelogState::loadingScreenEnded() const {
    return loadingEnded_;
}

void RelogState::finishLoadingScreens() {
    loadingCount_ = 0;
    loadingEnded_ = false;
}

}
