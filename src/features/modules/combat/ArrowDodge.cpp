#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

constexpr double kGravity = 0.05;
constexpr double kDrag = 0.99;
constexpr double kMovingSpeed = 0.05;
constexpr int kMaximumSearch = 500;
constexpr double kWalkSpeed = 0.13;
constexpr std::array<double, 3> kWalkRamp = {0.05, 0.09, 0.12};
constexpr int kReactionMinimum = 3;
constexpr int kReactionMaximum = 6;
constexpr int kWalkRest = 10;

const std::set<std::string> kArrows = {"minecraft:arrow"};
const std::set<std::string> kProjectiles = {
    "minecraft:arrow",          "minecraft:thrown_trident", "minecraft:snowball",       "minecraft:egg",
    "minecraft:splash_potion",  "minecraft:lingering_potion", "minecraft:fireball",     "minecraft:small_fireball",
    "minecraft:wither_skull",   "minecraft:wind_charge_projectile", "minecraft:breeze_wind_charge_projectile",
    "minecraft:shulker_bullet", "minecraft:llama_spit"};

const std::string kVelocity = "Velocity";
const std::string kPacket = "Packet";
const std::string kWalk = "Walk";

class ArrowDodge final : public Module {
public:
    ArrowDodge()
        : Module({"arrow_dodge", "ArrowDodge", ModuleCategory::Combat, "Tries to dodge arrows coming at you.", false,
                  {"adodge"}}),
          moveType_(choice("move_type", "Move Type", {kVelocity, kPacket, kWalk}, kVelocity)),
          moveSpeed_(decimal("move_speed", "Move Speed", 1.0, 0.01, 5.0, 0.01)),
          distanceCheck_(decimal("distance_check", "Distance Check", 1.0, 0.01, 5.0, 0.01)),
          groundCheck_(toggle("ground_check", "Ground Check", true)),
          allProjectiles_(toggle("all_projectiles", "All Projectiles", false)),
          ignoreOwn_(toggle("ignore_own", "Ignore Own", true)),
          simulationSteps_(integer("simulation_steps", "Simulation Steps", 500, 0, 5000)) {
        setArrayInfo({"move_type"});
        moveType_.setHint("Velocity pushes you; Packet moves you at once; Walk walks there");
        distanceCheck_.setHint("How close a projectile may pass and still count as a miss");
        groundCheck_.setHint("Never dodge off a ledge");
        simulationSteps_.setHint("How far ahead each projectile is followed; 0 for no limit");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (walkTicks_ <= 0 || reaction_ > 0) return;
            const double yaw = event.context().world().player().yaw * 3.14159265358979 / 180.0;
            const double forward = -walk_.x * std::sin(yaw) + walk_.z * std::cos(yaw);
            const double strafe = walk_.x * std::cos(yaw) + walk_.z * std::sin(yaw);
            packet.mMotionX = static_cast<float>(strafe);
            packet.mMotionY = static_cast<float>(forward);
            packet.mAnalogMoveVectorX = packet.mRawMoveVectorX = packet.mMotionX;
            packet.mAnalogMoveVectorY = packet.mRawMoveVectorY = packet.mMotionY;
            const auto key = [&packet](bool on, PlayerAuthInputData flag) {
                if (on) addInputFlag(packet, flag);
            };
            key(forward > 0.3, PlayerAuthInputData::Up);
            key(forward < -0.3, PlayerAuthInputData::Down);
            key(strafe > 0.3, PlayerAuthInputData::Left);
            key(strafe < -0.3, PlayerAuthInputData::Right);
            event.markModified();
        });
    }

    void onDisable(ModuleContext &) override {
        walkTicks_ = 0;
        reaction_ = 0;
        rest_ = 0;
        points_.clear();
        last_.clear();
    }

    void onTick(ModuleContext &context) override {
        simulate(context);
        const bool threatened = !points_.empty() && !clear(context, {}, false);
        if (reaction_ > 0) {
            --reaction_;
            if (!threatened) walkTicks_ = 0;
            return;
        }
        if (walkTicks_ > 0) {
            --walkTicks_;
            const double speed = walkStep_ < static_cast<int>(kWalkRamp.size()) ? kWalkRamp[walkStep_] : kWalkSpeed;
            ++walkStep_;
            push(context, {walk_.x * speed, 0.0, walk_.z * speed});
            if (walkTicks_ == 0) rest_ = kWalkRest;
            return;
        }
        if (rest_ > 0) {
            --rest_;
            return;
        }
        if (!threatened) return;
        double speed = moveSpeed_.value();
        for (int attempt = 0; attempt < kMaximumSearch; ++attempt) {
            std::shuffle(directions_.begin(), directions_.end(), random_);
            for (const auto &direction : directions_) {
                const CombatVec step{direction.x * speed, 0.0, direction.z * speed};
                if (clear(context, step, true)) {
                    move(context, step);
                    return;
                }
            }
            speed += moveSpeed_.value();
        }
    }

private:
    void simulate(ModuleContext &context) {
        points_.clear();
        const auto &world = context.world();
        const auto &self = world.player();
        const auto &kinds = allProjectiles_.value() ? kProjectiles : kArrows;
        const int steps = simulationSteps_.value() > 0 ? simulationSteps_.value() : 100000;
        std::unordered_map<uint64_t, CombatVec> seen;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (kinds.count(entity.identifier) == 0) continue;
            if (ignoreOwn_.value() && entity.ownerUniqueId != 0 && entity.ownerUniqueId == self.uniqueId) continue;
            CombatVec position{entity.position.x, entity.position.y, entity.position.z};
            seen[runtimeId] = position;
            CombatVec velocity{entity.velocity.x, entity.velocity.y, entity.velocity.z};
            if (const auto last = last_.find(runtimeId); last != last_.end()) {
                const CombatVec moved = position - last->second;
                if (moved.x != 0.0 || moved.y != 0.0 || moved.z != 0.0) velocity = moved;
            }
            if (std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z) < kMovingSpeed) {
                continue;
            }
            for (int step = 0; step < steps; ++step) {
                points_.push_back(position);
                position = position + velocity;
                velocity = {velocity.x * kDrag, velocity.y * kDrag - kGravity, velocity.z * kDrag};
                if (solidAt(context, position) || position.y < -128.0) break;
            }
        }
        last_ = std::move(seen);
    }

    static double distanceSquared(const CombatVec &left, const CombatVec &right) {
        const double x = left.x - right.x;
        const double y = left.y - right.y;
        const double z = left.z - right.z;
        return x * x + y * y + z * z;
    }

    bool clear(ModuleContext &context, const CombatVec &offset, bool checkGround) const {
        const auto feet = context.world().player().feetPosition();
        const CombatVec body{feet.x + offset.x, feet.y + offset.y, feet.z + offset.z};
        const CombatVec head{body.x, body.y + 1.0, body.z};
        const double limit = distanceCheck_.value() * distanceCheck_.value();
        for (const auto &point : points_) {
            if (distanceSquared(point, body) < limit || distanceSquared(point, head) < limit) return false;
        }
        if (!checkGround) return true;
        const CombatVec block{std::floor(feet.x) + std::round(offset.x) + 0.5, std::floor(feet.y) + 0.5,
                              std::floor(feet.z) + std::round(offset.z) + 0.5};
        if (solidAt(context, block) || solidAt(context, {block.x, block.y + 1.0, block.z})) return false;
        return !groundCheck_.value() || solidAt(context, {block.x, block.y - 1.0, block.z});
    }

    void move(ModuleContext &context, const CombatVec &step) {
        const auto &self = context.world().player();
        if (moveType_.value() == kWalk) {
            const double length = std::sqrt(step.x * step.x + step.z * step.z);
            if (length <= 0.0) return;
            walk_ = {step.x / length, 0.0, step.z / length};
            double covered = 0.0;
            walkTicks_ = 0;
            while (covered < length) {
                covered += walkTicks_ < static_cast<int>(kWalkRamp.size()) ? kWalkRamp[walkTicks_] : kWalkSpeed;
                ++walkTicks_;
            }
            walkStep_ = 0;
            reaction_ = std::uniform_int_distribution<int>(kReactionMinimum, kReactionMaximum)(random_);
            return;
        }
        if (moveType_.value() == kPacket) {
            context.teleporter().teleport({self.position.x + step.x, self.position.y + step.y, self.position.z + step.z});
            return;
        }
        push(context, step);
    }

    static void push(ModuleContext &context, const CombatVec &motion) {
        const auto &self = context.world().player();
        SetActorMotionPacket packet;
        packet.mRuntimeActorId = self.runtimeId;
        packet.mMotion = {static_cast<float>(motion.x), motion.y != 0.0 ? static_cast<float>(motion.y) : self.velocity.y,
                          static_cast<float>(motion.z)};
        packet.mTick = static_cast<uint64_t>(std::max<int64_t>(0, self.tick));
        context.sendToPlayer(packet);
    }

    ChoiceSetting &moveType_;
    DecimalSetting &moveSpeed_;
    DecimalSetting &distanceCheck_;
    ToggleSetting &groundCheck_;
    ToggleSetting &allProjectiles_;
    ToggleSetting &ignoreOwn_;
    IntegerSetting &simulationSteps_;
    std::vector<CombatVec> points_;
    std::unordered_map<uint64_t, CombatVec> last_;
    std::array<CombatVec, 8> directions_{{{1, 0, 1}, {0, 0, 1}, {-1, 0, 1}, {1, 0, 0},
                                          {-1, 0, 0}, {1, 0, -1}, {0, 0, -1}, {-1, 0, -1}}};
    CombatVec walk_;
    int walkTicks_ = 0;
    int walkStep_ = 0;
    int reaction_ = 0;
    int rest_ = 0;
    std::mt19937 random_{std::random_device{}()};
};

SOLAR_MODULE(ArrowDodge);

}
}
