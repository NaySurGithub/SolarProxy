#include "solar/game/pathfinding/CoarseRoute.h"
#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kEyeHeight = 1.62f;
constexpr std::chrono::milliseconds kRepathInterval{750};
constexpr double kRepathMoveSquared = 2.25;
constexpr double kWaypointReached = 0.25;

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

MotionVector toMotion(const Vector3f &value) {
    return {value.x, value.y, value.z};
}

double length(const MotionVector &value) {
    return std::sqrt(static_cast<double>(value.x) * value.x + static_cast<double>(value.y) * value.y +
                     static_cast<double>(value.z) * value.z);
}

class Follow final : public Module {
public:
    Follow()
        : Module({"follow", "Follow", ModuleCategory::Movement, "follow a selected tracked player"}),
          target_(text("target", "Player Name", "nearest", 64)),
          distance_(decimal("distance", "Follow Distance", 2.0, 0.5, 10.0, 0.5)),
          speed_(decimal("speed", "Movement Speed", 0.2, 0.05, 0.5, 0.05)) {
        setUsages({"<player|nearest>"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (step(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

    void onSettingsChanged(ModuleContext &) override {
        reset();
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return false;
        }
        host->setSetting(*this, target_, arguments.front());
        reset();
        host->setEnabled(*this, true);
        return true;
    }

private:
    void reset() {
        path_.clear();
        waypoint_ = 0;
        lastPath_ = {};
        targetRuntime_ = 0;
    }

    const Entity *selectTarget(ModuleContext &context) const {
        const auto selection = trimmed(target_.value());
        const bool nearest = selection.empty() || lowered(selection) == "nearest";
        const auto &world = context.world();
        const auto origin = world.player().position;
        const Entity *best = nullptr;
        double bestDistance = std::numeric_limits<double>::max();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == world.player().runtimeId || !entity.isPlayer() || isDead(entity)) {
                continue;
            }
            if (!nearest && lowered(entity.name) != lowered(selection)) {
                continue;
            }
            const double x = entity.position.x - origin.x;
            const double y = entity.position.y - origin.y;
            const double z = entity.position.z - origin.z;
            const double distance = x * x + y * y + z * z;
            if (distance < bestDistance) {
                bestDistance = distance;
                best = &entity;
            }
        }
        return best;
    }

    bool rebuild(ModuleContext &context, const NavigationWorld &terrain, const MotionVector &origin,
                 const Entity &target) {
        const auto destination = toMotion(target.feetPosition());
        const auto route = CoarseRoute::find(terrain, origin, destination, context.teleporter().pathOptions());
        lastPath_ = Clock::now();
        lastTarget_ = destination;
        targetRuntime_ = target.runtimeId;
        waypoint_ = 0;
        if (route.reached) {
            path_ = route.waypoints;
        } else {
            path_.clear();
        }
        return route.reached;
    }

    bool step(ModuleContext &context, PlayerAuthInputPacket &input) {
        if (ridingVehicle(input) || moduleEnabled(context, "fly") || moduleEnabled(context, "jetpack") ||
            moduleEnabled(context, "free_cam")) {
            return false;
        }
        const auto *target = selectTarget(context);
        if (target == nullptr) {
            return false;
        }
        const MotionVector origin{input.mPosition.x, input.mPosition.y - kEyeHeight, input.mPosition.z};
        const auto targetFeet = toMotion(target->feetPosition());
        if (length(targetFeet - origin) <= std::max(distance_.value(), 0.5)) {
            return false;
        }
        const NavigationWorld terrain(context.blocks());
        const bool repath = targetRuntime_ != target->runtimeId || path_.empty() || waypoint_ >= path_.size() ||
                            Clock::now() - lastPath_ >= kRepathInterval ||
                            std::pow(length(targetFeet - lastTarget_), 2) >= kRepathMoveSquared;
        if (repath && !rebuild(context, terrain, origin, *target)) {
            return false;
        }
        while (waypoint_ < path_.size() && length(path_[waypoint_] - origin) <= kWaypointReached) {
            ++waypoint_;
        }
        if (waypoint_ >= path_.size()) {
            return false;
        }
        MotionVector delta = path_[waypoint_] - origin;
        const double distance = length(delta);
        const double speed = std::clamp(speed_.value(), 0.05, 0.5);
        if (distance > speed) {
            const auto scale = static_cast<float>(speed / distance);
            delta = {delta.x * scale, delta.y * scale, delta.z * scale};
        }
        const MotionVector next = origin + delta;
        if (!terrain.safe(next, false) || !terrain.supported(next)) {
            reset();
            return false;
        }
        applyMovementOffset(context, input, {delta.x, delta.y, delta.z}, true);
        return true;
    }

    TextSetting &target_;
    DecimalSetting &distance_;
    DecimalSetting &speed_;
    std::vector<MotionVector> path_;
    size_t waypoint_ = 0;
    Clock::time_point lastPath_{};
    MotionVector lastTarget_;
    uint64_t targetRuntime_ = 0;
};

SOLAR_MODULE(Follow);

}
}
