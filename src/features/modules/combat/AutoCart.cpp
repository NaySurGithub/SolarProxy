#include "solar/game/world/Ballistics.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Explosion.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/Placement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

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

const std::string kRail = "minecraft:rail";
const std::string kTntMinecart = "minecraft:tnt_minecart";
const std::string kBow = "minecraft:bow";
const std::string kHotbar = "Hotbar";
const std::string kInventory = "Inventory";
constexpr std::chrono::milliseconds kStepTimeout{750};
constexpr std::chrono::milliseconds kStepDelay{100};
constexpr int kMinimumDrawMs = 1000;
constexpr double kCartHeight = 0.7;
constexpr double kAimRatio = 0.5;
constexpr double kBlastRadius = 4.0 * 2.0;
constexpr double kSafeMargin = 1.0;
constexpr double kCartNearSquared = 2.25;
constexpr double kAimDistance = 10.0;
constexpr double kPi = 3.14159265358979323846;

enum class Phase {
    Idle,
    AwaitRail,
    AwaitCart,
    Drawing
};

CombatVec centreOf(const BlockPos &position) {
    return {position.x + 0.5, position.y + 0.5, position.z + 0.5};
}

ExplosionBox boxOf(const CombatVec &feet, double width, double height) {
    const double half = width / 2.0;
    return {{feet.x - half, feet.y, feet.z - half}, {feet.x + half, feet.y + height, feet.z + half}};
}

class AutoCart final : public Module {
public:
    AutoCart()
        : Module({"auto_cart", "AutoCart", ModuleCategory::Combat,
                  "Drops a rail and a TNT minecart next to the target, then sets it off with the bow.", false,
                  {"cart"}}),
          radius_(decimal("range", "Range", 5.0, 1.0, 8.0, 0.5)),
          drawMs_(integer("draw_ms", "Draw Time (ms)", 1100, 1000, 1600)),
          takeFrom_(choice("take_from", "Take Items From", {kHotbar, kInventory}, kHotbar)),
          includeMobs_(toggle("include_mobs", "Include Mobs", false)),
          stopWhenEating_(toggle("stop_when_eating", "Stop When Eating", true)),
          safeMode_(toggle("safe_mode", "Safe Mode", true)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (aim_.apply(packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &) override {
        phase_ = Phase::Idle;
        aim_.reset();
    }

    void onTick(ModuleContext &context) override {
        if (stopWhenEating_.value() && context.automation().eating) {
            return;
        }
        const auto now = Clock::now();
        if (now - lastAction_ < kStepDelay) {
            return;
        }
        if (phase_ != Phase::Idle && phase_ != Phase::Drawing && now - since_ > kStepTimeout) {
            phase_ = Phase::Idle;
            return;
        }
        switch (phase_) {
        case Phase::AwaitRail:
            placeCart(context);
            return;
        case Phase::AwaitCart:
            startDraw(context);
            return;
        case Phase::Drawing:
            release(context);
            return;
        case Phase::Idle:
            break;
        }
        start(context);
    }

private:
    std::optional<int> itemSlot(ModuleContext &context, const std::string &identifier) const {
        return usableItemSlot(context, identifier, takeFrom_.value() == kInventory);
    }

    static CombatVec eye(ModuleContext &context) {
        return toCombatVec(context.world().player().position);
    }

    bool validTarget(ModuleContext &context, const Entity &target, double radius) const {
        if (target.runtimeId == context.world().player().runtimeId || isDead(target)) {
            return false;
        }
        if (!target.isPlayer() && !includeMobs_.value()) {
            return false;
        }
        if (target.isPlayer() && context.friends().contains(target)) {
            return false;
        }
        const CombatVec delta = toCombatVec(target.position) - eye(context);
        return delta.dot(delta) <= radius * radius;
    }

    const Entity *selectTarget(ModuleContext &context, double radius) const {
        if (const auto *current = combatTarget(context); current != nullptr && validTarget(context, *current, radius)) {
            return current;
        }
        const auto self = eye(context);
        const Entity *best = nullptr;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (!validTarget(context, entity, radius)) {
                continue;
            }
            const CombatVec delta = toCombatVec(entity.position) - self;
            const double distance = delta.dot(delta);
            if (best == nullptr || distance < bestDistance) {
                best = &entity;
                bestDistance = distance;
            }
        }
        return best;
    }

    static bool safeSpot(ModuleContext &context, const CombatVec &centre, const Entity &target) {
        const auto targetFeet = toCombatVec(target.feetPosition());
        const double targetDamage =
            explosionDamage(context, centre, {targetFeet.x, targetFeet.y + target.height / 2.0, targetFeet.z},
                            boxOf(targetFeet, target.width, target.height), kBlastRadius);
        if (targetDamage <= 0.0) {
            return false;
        }
        const auto selfFeet = toCombatVec(context.world().player().feetPosition());
        const double selfDamage = explosionDamage(
            context, centre, {selfFeet.x, selfFeet.y + kDefaultEntityHeight / 2.0, selfFeet.z},
            boxOf(selfFeet, kDefaultEntityWidth, kDefaultEntityHeight), kBlastRadius);
        return targetDamage > selfDamage + kSafeMargin;
    }

    bool cartAt(ModuleContext &context, const BlockPos &spot) const {
        const auto centre = centreOf(spot);
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (entity.identifier != kTntMinecart) {
                continue;
            }
            const CombatVec delta = toCombatVec(entity.position) - centre;
            if (delta.dot(delta) <= kCartNearSquared) {
                return true;
            }
        }
        return false;
    }

    void advance(Phase phase) {
        phase_ = phase;
        since_ = Clock::now();
        lastAction_ = since_;
    }

    void start(ModuleContext &context) {
        const auto held = itemIdentifier(context.inventory().heldItem());
        const std::string suffix = "minecart";
        if (held.size() >= suffix.size() && held.compare(held.size() - suffix.size(), suffix.size(), suffix) == 0) {
            return;
        }
        const double radius = std::clamp(radius_.value(), 1.0, 8.0);
        const auto *target = selectTarget(context, radius);
        if (target == nullptr) {
            return;
        }
        const bool safe = safeMode_.value();
        const auto spot = placementBeside(context, *target, [&context, target, safe](const BlockPos &candidate) {
            return !safe || safeSpot(context, centreOf(candidate), *target);
        });
        if (!spot) {
            return;
        }
        const auto rail = itemSlot(context, kRail);
        if (!rail || !itemSlot(context, kTntMinecart) || !itemSlot(context, kBow)) {
            return;
        }
        aim_.face(context, {spot->x + 0.5, static_cast<double>(spot->y), spot->z + 0.5}, ServerAim::kServerSide);
        if (!clickBlockWith(context, *rail, {spot->x, spot->y - 1, spot->z}, kBlockFaceUp, {0.5f, 1.0f, 0.5f})) {
            return;
        }
        spot_ = *spot;
        advance(Phase::AwaitRail);
    }

    void placeCart(ModuleContext &context) {
        const auto name = blockNameAt(context.blocks(), spot_.x, spot_.y, spot_.z);
        if (!name || name->find("rail") == std::string::npos) {
            return;
        }
        const auto cart = itemSlot(context, kTntMinecart);
        if (!cart) {
            phase_ = Phase::Idle;
            return;
        }
        aim_.face(context, centreOf(spot_), ServerAim::kServerSide);
        if (!clickBlockWith(context, *cart, spot_, kBlockFaceUp, {0.5f, 1.0f, 0.5f})) {
            phase_ = Phase::Idle;
            return;
        }
        advance(Phase::AwaitCart);
    }

    void startDraw(ModuleContext &context) {
        if (!cartAt(context, spot_)) {
            return;
        }
        const auto bow = itemSlot(context, kBow);
        if (!bow) {
            phase_ = Phase::Idle;
            return;
        }
        auto &inventory = context.inventory();
        returnSlot_ = inventory.selectedSlot();
        bowSlot_ = *bow;
        if (bowSlot_ != returnSlot_) {
            inventory.equip(bowSlot_, false);
        }
        const auto item = inventory.item({ContainerKind::Inventory, bowSlot_});
        context.sendToServer(clickAirTransaction(bowSlot_, item, context.world().player().position));
        drawStart_ = Clock::now();
        advance(Phase::Drawing);
    }

    int drawMs() const {
        return std::max(static_cast<int>(drawMs_.value()), kMinimumDrawMs);
    }

    void aimAtCart(ModuleContext &context) {
        const CombatVec target{spot_.x + 0.5, spot_.y + kCartHeight * kAimRatio, spot_.z + 0.5};
        const auto origin = eye(context);
        const CombatVec delta = target - origin;
        const double distance = std::sqrt(delta.x * delta.x + delta.z * delta.z);
        const double yaw = yawPitchTowards(delta).first;
        double pitch = -std::atan2(delta.y, distance) * 180.0 / kPi;
        const int ticks = std::min(drawMs() / 50, kFullBowDraw);
        if (const auto solved = solveArrow(context, origin, yaw, arrowSpeed(ticks), distance, delta.y)) {
            pitch = -solved->angle * 180.0 / kPi;
        }
        aim_.face(context, origin + lookDirection(yaw, pitch) * kAimDistance, ServerAim::kServerSide);
    }

    void release(ModuleContext &context) {
        if (Clock::now() - drawStart_ < std::chrono::milliseconds(drawMs())) {
            return;
        }
        aimAtCart(context);
        auto &inventory = context.inventory();
        const auto item = inventory.item({ContainerKind::Inventory, bowSlot_});
        context.sendToServer(releaseItemTransaction(bowSlot_, item, context.world().player().position));
        phase_ = Phase::Idle;
        lastAction_ = Clock::now();
        if (returnSlot_ != bowSlot_) {
            inventory.equip(returnSlot_, false);
        }
    }

    DecimalSetting &radius_;
    IntegerSetting &drawMs_;
    ChoiceSetting &takeFrom_;
    ToggleSetting &includeMobs_;
    ToggleSetting &stopWhenEating_;
    ToggleSetting &safeMode_;
    ServerAim aim_;
    Phase phase_ = Phase::Idle;
    BlockPos spot_;
    Clock::time_point since_{};
    Clock::time_point lastAction_{};
    Clock::time_point drawStart_{};
    int bowSlot_ = 0;
    int returnSlot_ = 0;
};

SOLAR_MODULE(AutoCart);

}
}
