#include "solar/game/world/Combat.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

const std::string kFireball = "minecraft:fireball";
constexpr double kMaximumRange = 5.0;
constexpr double kAimDistance = 16.0;
constexpr std::chrono::milliseconds kRetry{400};
constexpr std::chrono::milliseconds kDelay{80};
constexpr std::chrono::seconds kForget{5};

class AntiFireball final : public Module {
public:
    AntiFireball()
        : Module({"anti_fireball", "AntiFireball", ModuleCategory::Combat,
                  "Bats away incoming fireballs, sending them back the way they came.", false, {"afb"}}),
          range_(decimal("range", "Range", 5.0, 1.0, 5.0, 0.5)) {
    }

    void onDisable(ModuleContext &) override {
        hits_.clear();
        lastAt_ = {};
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (now - lastAt_ < kDelay) {
            return;
        }
        for (auto hit = hits_.begin(); hit != hits_.end();) {
            hit = now - hit->second > kForget ? hits_.erase(hit) : std::next(hit);
        }
        const auto &world = context.world();
        const auto &player = world.player();
        const double radius = std::min(std::max(range_.value(), 1.0), kMaximumRange);
        const auto feet = toCombatVec(player.feetPosition());
        const auto eye = toCombatVec(player.position);
        const Entity *best = nullptr;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (entity.identifier != kFireball) {
                continue;
            }
            const auto position = toCombatVec(entity.position);
            const auto offset = position - feet;
            const double distance = std::sqrt(offset.dot(offset));
            if (distance > radius || !incoming(entity, eye) || recentlyHit(runtimeId, now)) {
                continue;
            }
            if (best == nullptr || distance < bestDistance) {
                best = &entity;
                bestDistance = distance;
            }
        }
        if (best == nullptr) {
            return;
        }
        const auto aim = aimPoint(*best, eye);
        const auto [yaw, pitch] = yawPitchTowards(aim - eye);
        auto look = context.teleporter().syntheticInput({player.position.x, player.position.y, player.position.z});
        look->mRotation = {static_cast<float>(pitch), static_cast<float>(yaw), static_cast<float>(yaw)};
        look->mInteractRotationX = static_cast<float>(pitch);
        look->mInteractRotationY = static_cast<float>(yaw);
        context.sendToServer(*look);
        registerClick(context, true);
        sendAttack(context, *best);
        hits_[best->runtimeId] = now;
        lastAt_ = now;
    }

private:
    static bool incoming(const Entity &entity, const CombatVec &eye) {
        const auto velocity = toCombatVec(entity.velocity);
        if (velocity.dot(velocity) < 1e-6) {
            return true;
        }
        return velocity.dot(eye - toCombatVec(entity.position)) > 0.0;
    }

    static CombatVec aimPoint(const Entity &entity, const CombatVec &eye) {
        const auto velocity = toCombatVec(entity.velocity);
        const double length = std::sqrt(velocity.dot(velocity));
        if (length * length < 1e-6) {
            return toCombatVec(entity.position);
        }
        return eye - velocity * (kAimDistance / length);
    }

    bool recentlyHit(uint64_t runtimeId, Clock::time_point now) const {
        const auto found = hits_.find(runtimeId);
        return found != hits_.end() && now - found->second < kRetry;
    }

    DecimalSetting &range_;
    std::map<uint64_t, Clock::time_point> hits_;
    Clock::time_point lastAt_{};
};

SOLAR_MODULE(AntiFireball);

}
}
