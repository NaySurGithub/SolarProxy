#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kThrowDelay{100};
constexpr std::chrono::milliseconds kRestoreDelay{200};
constexpr float kThrowPitch = -20.0f;
constexpr double kPi = 3.14159265358979323846;
const std::string kEnderPearl = "minecraft:ender_pearl";

bool enderPearl(const ItemStack &item) {
    return item.mCount > 0 && itemIdentifier(item) == kEnderPearl;
}

class AutoPearl final : public Module {
public:
    AutoPearl()
        : Module({"auto_pearl", "AutoPearl", ModuleCategory::Combat,
                  "throw a pearl away from nearby enemies at low health", false, {"apearl"}}),
          hearts_(decimal("hearts", "Health (hearts)", 4.0, 0.5, 9.5, 0.5)),
          enemyRange_(decimal("enemy_range", "Enemy Range", 12.0, 2.0, 32.0, 1.0)),
          cooldown_(decimal("cooldown", "Cooldown (seconds)", 10.0, 1.0, 60.0, 1.0)) {
    }

    void onDisable(ModuleContext &context) override {
        if (pending_ && pending_->originalSlot != pending_->slot) {
            context.inventory().equip(pending_->originalSlot, true);
        }
        pending_.reset();
    }

    void onTick(ModuleContext &context) override {
        if (pending_) {
            execute(context);
            return;
        }
        const auto &player = context.world().player();
        const double hearts = hearts_.value();
        if (hearts <= 0.0 || player.health <= 0.0f || player.health > hearts * 2.0) {
            return;
        }
        const auto cooldown = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(std::max(cooldown_.value(), 0.0)));
        if (lastUse_ && Clock::now() - *lastUse_ < cooldown) {
            return;
        }
        const auto *target = nearestEnemy(context, std::max(enemyRange_.value(), 0.0));
        if (target == nullptr) {
            return;
        }
        const auto slot = pearlSlot(context);
        if (!slot) {
            return;
        }
        auto &inventory = context.inventory();
        Throw state;
        state.slot = *slot;
        state.originalSlot = inventory.selectedSlot();
        inventory.equip(*slot, true);
        state.item = inventory.item({ContainerKind::Inventory, *slot});
        state.target = target->runtimeId;
        state.throwAt = Clock::now() + kThrowDelay;
        pending_ = state;
    }

private:
    struct Throw {
        int slot = 0;
        int originalSlot = 0;
        ItemStack item;
        uint64_t target = 0;
        Clock::time_point throwAt;
        Clock::time_point restoreAt;
        bool thrown = false;
    };

    static const Entity *nearestEnemy(ModuleContext &context, double radius) {
        const auto &world = context.world();
        const auto &origin = world.player().position;
        const Entity *nearest = nullptr;
        double nearestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == world.player().runtimeId || !entity.isPlayer() || isDead(entity) ||
                context.friends().contains(entity) || isCombatBot(context, entity)) {
                continue;
            }
            const double x = entity.position.x - origin.x;
            const double y = entity.position.y - origin.y;
            const double z = entity.position.z - origin.z;
            const double distance = x * x + y * y + z * z;
            if (distance <= radius * radius && distance < nearestDistance) {
                nearest = &entity;
                nearestDistance = distance;
            }
        }
        return nearest;
    }

    static std::optional<int> pearlSlot(ModuleContext &context) {
        auto &inventory = context.inventory();
        if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, enderPearl)) {
            return slot;
        }
        const auto stored = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, enderPearl);
        if (!stored) {
            return std::nullopt;
        }
        const auto empty = inventory.emptyHotbarSlot();
        if (!empty) {
            return std::nullopt;
        }
        inventory.moveToHotbar(*stored, *empty);
        return empty;
    }

    void execute(ModuleContext &context) {
        const auto now = Clock::now();
        if (!pending_->thrown) {
            if (now < pending_->throwAt) {
                return;
            }
            pending_->thrown = true;
            pending_->restoreAt = now + kRestoreDelay;
            throwPearl(context, *pending_);
            return;
        }
        if (now < pending_->restoreAt) {
            return;
        }
        if (pending_->originalSlot != pending_->slot) {
            context.inventory().equip(pending_->originalSlot, true);
        }
        pending_.reset();
    }

    void throwPearl(ModuleContext &context, const Throw &state) {
        const auto *target = context.world().entity(state.target);
        if (target == nullptr || isDead(*target)) {
            return;
        }
        const auto &position = context.world().player().position;
        const double awayX = position.x - target->position.x;
        const double awayZ = position.z - target->position.z;
        if (std::abs(awayX) + std::abs(awayZ) < 0.001) {
            return;
        }
        const auto yaw = static_cast<float>(std::atan2(-awayX, awayZ) * 180.0 / kPi);
        auto look = context.teleporter().syntheticInput({position.x, position.y, position.z});
        look->mRotation = {kThrowPitch, yaw, yaw};
        look->mInteractRotationX = kThrowPitch;
        look->mInteractRotationY = yaw;
        context.sendToServer(*look);
        auto transaction = clickAirTransaction(state.slot, state.item, position);
        transaction.mBlockFace = -1;
        transaction.mTriggerType = ItemUseTriggerType::PlayerInput;
        transaction.mClientInteractPrediction = ItemUsePredictedResult::Success;
        context.sendToServer(transaction);
        context.flushServer();
        lastUse_ = Clock::now();
    }

    DecimalSetting &hearts_;
    DecimalSetting &enemyRange_;
    DecimalSetting &cooldown_;
    std::optional<Throw> pending_;
    std::optional<Clock::time_point> lastUse_;
};

SOLAR_MODULE(AutoPearl);

}
}
