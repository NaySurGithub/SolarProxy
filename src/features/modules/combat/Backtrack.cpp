#include "solar/core/ChatStyle.h"
#include "solar/core/Identifiers.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/MoveActorDeltaPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kMaximumWindow{1000};
constexpr std::chrono::milliseconds kRangeAcquireInterval{50};
constexpr std::chrono::milliseconds kRangeReleaseDelay{100};
constexpr size_t kQueueLimit = 256;
constexpr int kDelayLimit = 5000;
constexpr float kGhostVisualOffset = 0.6f;
constexpr int32_t kGhostMark = 30900;
const std::array<const char *, 60> kOutlinedItems = {
    "minecraft:wooden_sword",
    "minecraft:stone_sword",
    "minecraft:iron_sword",
    "minecraft:golden_sword",
    "minecraft:diamond_sword",
    "minecraft:netherite_sword",
    "minecraft:wooden_axe",
    "minecraft:stone_axe",
    "minecraft:iron_axe",
    "minecraft:golden_axe",
    "minecraft:diamond_axe",
    "minecraft:netherite_axe",
    "minecraft:wooden_pickaxe",
    "minecraft:stone_pickaxe",
    "minecraft:iron_pickaxe",
    "minecraft:golden_pickaxe",
    "minecraft:diamond_pickaxe",
    "minecraft:netherite_pickaxe",
    "minecraft:wooden_shovel",
    "minecraft:stone_shovel",
    "minecraft:iron_shovel",
    "minecraft:golden_shovel",
    "minecraft:diamond_shovel",
    "minecraft:netherite_shovel",
    "minecraft:wooden_hoe",
    "minecraft:stone_hoe",
    "minecraft:iron_hoe",
    "minecraft:golden_hoe",
    "minecraft:diamond_hoe",
    "minecraft:netherite_hoe",
    "minecraft:mace",
    "minecraft:bow",
    "minecraft:crossbow",
    "minecraft:trident",
    "minecraft:fishing_rod",
    "minecraft:golden_apple",
    "minecraft:enchanted_golden_apple",
    "minecraft:apple",
    "minecraft:ender_pearl",
    "minecraft:snowball",
    "minecraft:egg",
    "minecraft:totem_of_undying",
    "minecraft:arrow",
    "minecraft:stick",
    "minecraft:bucket",
    "minecraft:water_bucket",
    "minecraft:lava_bucket",
    "minecraft:flint_and_steel",
    "minecraft:fire_charge",
    "minecraft:experience_bottle",
    "minecraft:ender_eye",
    "minecraft:blaze_rod",
    "minecraft:cooked_beef",
    "minecraft:bread",
    "minecraft:golden_carrot",
    "minecraft:wind_charge",
    "minecraft:end_crystal",
    "minecraft:diamond",
    "minecraft:emerald",
    "minecraft:iron_ingot"};

int32_t outlinedItem(const ItemStack &item) {
    const auto name = itemIdentifier(item);
    for (size_t index = 0; index < kOutlinedItems.size(); ++index) {
        if (name == kOutlinedItems[index]) return static_cast<int32_t>(index + 1);
    }
    return 0;
}
constexpr uint64_t kGhostId = (uint64_t{1} << 47) | (uint64_t{1} << 43);
const std::string kAttack = "Attack";
const std::string kRange = "Range";

struct QueuedMove {
    std::variant<MoveActorAbsolutePacket, MovePlayerPacket, MoveActorDeltaPacket> packet;
    Clock::time_point readyAt;
};

class Backtrack final : public Module {
public:
    Backtrack()
        : Module({"backtrack", "Backtrack", ModuleCategory::Combat,
                  "Delays other player positions so they appear closer."}),
          esp_(toggle("esp", "Backtrack ESP", false)),
          mode_(choice("mode", "Target Mode", {kAttack, kRange}, kAttack)),
          range_(decimal("range", "Range Mode Distance", 5.0, 1.0, 10.0, 0.5)),
          minDelay_(integer("min_delay", "Minimum Delay (ms)", 250, 1, 1000)),
          maxDelay_(integer("max_delay", "Maximum Delay (ms)", 300, 1, 1000)),
          trackingBuffer_(decimal("tracking_buffer", "Tracking Buffer (seconds)", 2.0, 0.0, 10.0, 0.1)) {
        setArrayInfo({"min_delay", "max_delay"}, "-", "ms");
        const auto line = [](const std::string &name, const std::string &text) {
            return chat::gray() + "- " + chat::code('6') + name + chat::gray() + ": " + text;
        };
        setForm(chat::gray() +
                    "Backtrack delays other player positions to make them appear closer so you can hit them from "
                    "far.\n" +
                    chat::gray() +
                    "Attack mode triggers backtrack when you attack a player. Range mode triggers it when a target "
                    "is nearby.\n" +
                    line("Backtrack ESP", "Shows a red ghost with a fixed visual side offset; it is not a hit target") + "\n" +
                    line("Attack Mode", "Backtrack on attack") + "\n" +
                    line("Range Mode", "Backtrack when a target is nearby") + "\n" +
                    line("Tracking Buffer", "The amount of time to keep a target in range mode after they get away"),
                false);
        onServerPacket<MoveActorAbsolutePacket>([this](MoveActorAbsolutePacket &packet, PacketEvent &event) {
            holdMove(packet, event, packet.mTeleported || packet.mForceMove);
        });
        onServerPacket<MovePlayerPacket>([this](MovePlayerPacket &packet, PacketEvent &event) {
            if (packet.mMode == MovePlayerMode::Respawn) dead_.erase(static_cast<uint64_t>(packet.mRuntimeActorId));
            holdMove(packet, event, packet.mMode == MovePlayerMode::Teleport || packet.mMode == MovePlayerMode::Respawn);
        });
        onServerPacket<MoveActorDeltaPacket>([this](MoveActorDeltaPacket &packet, PacketEvent &event) {
            holdMove(packet, event, packet.mForceMove || packet.mForceMoveLocalActor);
        });
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId == 18) { dead_.erase(packet.mRuntimeActorId); return; }
            if (packet.mEventId != 3 && packet.mEventId != 61) return;
            dead_.insert(packet.mRuntimeActorId);
            auto &context = event.context();
            if (context.automation().backtrackRequest == packet.mRuntimeActorId)
                context.automation().backtrackRequest = 0;
            if (packet.mRuntimeActorId == target_ || packet.mRuntimeActorId == rangeTarget_ ||
                (ghostShown_ && packet.mRuntimeActorId == ghostFor_) ||
                packet.mRuntimeActorId == context.world().player().runtimeId) {
                drop();
                hideGhost(context);
            }
        });
        onServerPacket<RemoveActorPacket>([this](RemoveActorPacket &packet, PacketEvent &event) {
            const auto *target = event.context().world().entity(target_);
            if (target && target->uniqueId == packet.mUniqueActorId) {
                drop();
                hideGhost(event.context());
            }
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &event) {
            drop(); hideGhost(event.context()); spawns_.clear(); held_.clear(); dead_.clear();
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &event) {
            drop(); hideGhost(event.context()); spawns_.clear(); held_.clear(); dead_.clear();
        });
        onServerPacket<AddPlayerPacket>([this](AddPlayerPacket &packet, PacketEvent &) {
            dead_.erase(static_cast<uint64_t>(packet.mRuntimeActorId));
            spawns_[static_cast<uint64_t>(packet.mRuntimeActorId)] = packet;
            held_[static_cast<uint64_t>(packet.mRuntimeActorId)] = outlinedItem(packet.mHand);
        });
        onServerPacket<MobEquipmentPacket>([this](MobEquipmentPacket &packet, PacketEvent &event) {
            if (packet.mContainerId != 0) return;
            const auto runtimeId = static_cast<uint64_t>(packet.mRuntimeActorId);
            const int32_t item = outlinedItem(packet.mItem);
            held_[runtimeId] = item;
            if (ghostShown_ && runtimeId == ghostFor_) sendGhostItem(event.context(), item);
        });
        onServerPacket<AnimatePacket>([this](AnimatePacket &packet, PacketEvent &event) {
            if (!ghostShown_ || packet.mRuntimeActorId != target_) return;
            AnimatePacket copy = packet;
            copy.mRuntimeActorId = kGhostId;
            event.context().sendToPlayer(copy);
        });
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            if (!ghostShown_ || static_cast<uint64_t>(packet.mRuntimeActorId) != target_) return;
            SetActorDataPacket copy;
            copy.mRuntimeActorId = static_cast<int64_t>(kGhostId);
            for (const auto &entry : packet.mMetadata.mEntries) {
                if (entry.mId == kEntityFlagsKey || entry.mId == kEntityFlagsTwoKey) copy.mMetadata.mEntries.push_back(entry);
            }
            if (!copy.mMetadata.mEntries.empty()) event.context().sendToPlayer(copy);
        });
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (const auto *entity = clientAttackTarget(context, packet)) {
                context.automation().backtrackRequest = entity->runtimeId;
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        context.automation().backtrackRequest = 0;
    }

    void onDisable(ModuleContext &context) override {
        if (mode_.value() == kRange && Clock::now() < windowUntil_) {
            rangeAcquireAfter_ = std::max(rangeAcquireAfter_, Clock::now() + kRangeReleaseDelay);
        }
        target_ = 0;
        windowUntil_ = {};
        rangeTarget_ = 0;
        rangeTargetUntil_ = {};
        flush(context, queue_.size());
        context.automation().backtrackRequest = 0;
        hideGhost(context);
    }

    void onClickTick(ModuleContext &context) override {
        for (auto it = dead_.begin(); it != dead_.end();) {
            if (*it != context.world().player().runtimeId && !context.world().entity(*it)) it = dead_.erase(it);
            else ++it;
        }
        if (dead_.count(context.world().player().runtimeId) != 0) {
            drop(); hideGhost(context); context.automation().backtrackRequest = 0; return;
        }
        if ((target_ != 0 && context.world().entity(target_) == nullptr) ||
            (rangeTarget_ != 0 && context.world().entity(rangeTarget_) == nullptr)) {
            drop();
        }
        const auto now = Clock::now();
        const auto ready = std::find_if(queue_.begin(), queue_.end(), [now](const QueuedMove &move) {
            return move.readyAt > now;
        });
        flush(context, static_cast<size_t>(ready - queue_.begin()));
        const auto requested = std::exchange(context.automation().backtrackRequest, 0);
        if (requested != 0 && mode_.value() != kRange) {
            arm(context, requested);
        }
        tickRange(context);
        updateGhost(context);
    }

private:
    template <typename Move>
    void holdMove(const Move &packet, PacketEvent &event, bool discontinuity) {
        if (target_ == 0 || static_cast<uint64_t>(packet.mRuntimeActorId) != target_) return;
        auto &context = event.context();
        if (discontinuity || Clock::now() >= windowUntil_ || queue_.size() >= kQueueLimit) {
            flush(context, queue_.size());
            if (discontinuity) {
                windowUntil_ = {};
                hideGhost(context);
            }
            return;
        }
        queue_.push_back({packet, windowUntil_});
        event.cancel();
    }

    void arm(ModuleContext &context, uint64_t runtimeId) {
        const auto now = Clock::now();
        if (now < windowUntil_ || runtimeId == 0) {
            return;
        }
        const auto *target = context.world().entity(runtimeId);
        if (target == nullptr || dead_.count(runtimeId) != 0 || isDead(*target) || !target->isPlayer() || context.friends().contains(*target)) {
            return;
        }
        flush(context, queue_.size());
        int low = minDelay_.value();
        int high = maxDelay_.value();
        if (low > high) {
            std::swap(low, high);
        }
        low = std::clamp(low, 1, kDelayLimit);
        high = std::max(std::min(high, kDelayLimit), low);
        std::uniform_int_distribution<int> spread(low, high);
        const auto delay = std::min<Clock::duration>(std::chrono::milliseconds(spread(random_)), kMaximumWindow);
        target_ = runtimeId;
        windowUntil_ = now + delay;
    }

    void tickRange(ModuleContext &context) {
        const auto now = Clock::now();
        if (mode_.value() != kRange || now < windowUntil_ || now <= rangeAcquireAfter_) {
            return;
        }
        rangeAcquireAfter_ = std::max(rangeAcquireAfter_, now + kRangeAcquireInterval);
        const double radius = std::clamp(range_.value(), 1.0, 10.0);
        const auto &world = context.world();
        const auto origin = world.player().position;
        const Entity *closest = nullptr;
        double closestDistance = radius * radius;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == world.player().runtimeId || dead_.count(runtimeId) != 0 || !entity.isPlayer() || isDead(entity) ||
                context.friends().contains(entity)) {
                continue;
            }
            const double x = entity.position.x - origin.x;
            const double y = entity.position.y - origin.y;
            const double z = entity.position.z - origin.z;
            const double distance = x * x + y * y + z * z;
            if (distance <= closestDistance) {
                closest = &entity;
                closestDistance = distance;
            }
        }
        if (closest != nullptr) {
            const double buffer = std::clamp(trackingBuffer_.value(), 0.0, 10.0);
            rangeTarget_ = closest->runtimeId;
            rangeTargetUntil_ =
                now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(buffer));
            arm(context, closest->runtimeId);
            return;
        }
        if (rangeTarget_ != 0 && now < rangeTargetUntil_) {
            arm(context, rangeTarget_);
        }
    }

    void updateGhost(ModuleContext &context) {
        const Entity *entity = nullptr;
        const bool running = target_ != 0 && (Clock::now() < windowUntil_ || !queue_.empty());
        if (esp_.value() && running) entity = context.world().entity(target_);
        if (entity != nullptr && ghostShown_ && ghostFor_ != target_) {
            hideGhost(context);
        }
        if (entity == nullptr || dead_.count(target_) != 0 || isDead(*entity)) {
            hideGhost(context);
            return;
        }
        if (!ghostShown_) {
            showGhost(context, *entity);
            return;
        }
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(kGhostId);
        move.mPosition = ghostPosition(context, *entity);
        move.mRotation = {entity->pitch, entity->yaw, entity->headYaw};
        move.mOnGround = entity->onGround;
        context.sendToPlayer(move);
    }

    static Vector3f ghostPosition(ModuleContext &context, const Entity &entity) {
        auto result = entity.position;
        const auto &viewer = context.world().player().position;
        const double dx = entity.position.x - viewer.x;
        const double dz = entity.position.z - viewer.z;
        const double length = std::hypot(dx, dz);
        if (length > 0.001) {
            result.x += static_cast<float>(dz / length) * kGhostVisualOffset;
            result.z -= static_cast<float>(dx / length) * kGhostVisualOffset;
        } else {
            result.x += kGhostVisualOffset;
        }
        return result;
    }

    void showGhost(ModuleContext &context, const Entity &entity) {
        const auto spawn = spawns_.find(entity.runtimeId);
        if (spawn == spawns_.end()) return;
        ghostUuid_ = Uuid::fromString(randomUuid());
        AddPlayerPacket player = spawn->second;
        player.mUuid = ghostUuid_;
        player.mUsername = chat::code('r');
        player.mRuntimeActorId = static_cast<int64_t>(kGhostId);
        player.mPosition = ghostPosition(context, entity);
        player.mRotation = {entity.pitch, entity.yaw, entity.headYaw};
        player.mHand = ItemStack{};
        player.mAbilities.mUniqueActorId = static_cast<int64_t>(kGhostId);
        player.mActorLinks.clear();
        EntityDataEntry mark;
        mark.mId = kEntitySkinIdKey;
        mark.mFormat = EntityDataFormat::Int;
        mark.mIntValue = kGhostMark;
        const auto size = [](int32_t id) {
            EntityDataEntry data;
            data.mId = id;
            data.mFormat = EntityDataFormat::Float;
            data.mFloatValue = 0.0f;
            return data;
        };
        auto &entries = player.mMetadata.mEntries;
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](const EntityDataEntry &entry) {
                          return entry.mId == kEntitySkinIdKey || entry.mId == kEntityWidthKey ||
                                 entry.mId == kEntityHeightKey || entry.mId == kEntityNameKey ||
                                 entry.mId == kEntityNameRawTextKey;
                      }),
                      entries.end());
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [](const EntityDataEntry &entry) { return entry.mId == kEntityVariantKey; }),
                      entries.end());
        EntityDataEntry item;
        item.mId = kEntityVariantKey;
        item.mFormat = EntityDataFormat::Int;
        const auto held = held_.find(entity.runtimeId);
        item.mIntValue = held == held_.end() ? 0 : held->second;
        entries.push_back(mark);
        entries.push_back(item);
        entries.push_back(size(kEntityWidthKey));
        entries.push_back(size(kEntityHeightKey));
        context.sendToPlayer(player);
        ghostShown_ = true;
        ghostFor_ = entity.runtimeId;
    }

    static void sendGhostItem(ModuleContext &context, int32_t item) {
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(kGhostId);
        EntityDataEntry entry;
        entry.mId = kEntityVariantKey;
        entry.mFormat = EntityDataFormat::Int;
        entry.mIntValue = item;
        data.mMetadata.mEntries = {entry};
        context.sendToPlayer(data);
    }

    void hideGhost(ModuleContext &context) {
        if (!ghostShown_) return;
        RemoveActorPacket remove;
        remove.mUniqueActorId = static_cast<int64_t>(kGhostId);
        context.sendToPlayer(remove);
        ghostShown_ = false;
        ghostFor_ = 0;
    }

    void flush(ModuleContext &context, size_t count) {
        for (size_t index = 0; index < count && !queue_.empty(); ++index) {
            std::visit([&context](const auto &packet) { context.sendToPlayer(packet); }, queue_.front().packet);
            queue_.pop_front();
        }
    }

    void drop() {
        target_ = 0;
        windowUntil_ = {};
        rangeTarget_ = 0;
        rangeTargetUntil_ = {};
        queue_.clear();
    }

    ToggleSetting &esp_;
    ChoiceSetting &mode_;
    DecimalSetting &range_;
    IntegerSetting &minDelay_;
    IntegerSetting &maxDelay_;
    DecimalSetting &trackingBuffer_;
    uint64_t target_ = 0;
    Clock::time_point windowUntil_{};
    Clock::time_point rangeAcquireAfter_{};
    uint64_t rangeTarget_ = 0;
    Clock::time_point rangeTargetUntil_{};
    std::deque<QueuedMove> queue_;
    bool ghostShown_ = false;
    uint64_t ghostFor_ = 0;
    Uuid ghostUuid_;
    std::unordered_set<uint64_t> dead_;
    std::unordered_map<uint64_t, AddPlayerPacket> spawns_;
    std::unordered_map<uint64_t, int32_t> held_;
    std::mt19937 random_{std::random_device{}()};
};

SOLAR_MODULE(Backtrack);

}
}
