#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/game/world/Abilities.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <optional>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kPlayerRadius = 0.29;
constexpr double kEyeHeight = 1.62;
constexpr double kPlayerHeight = 1.79;
constexpr double kSweepStep = 0.2;
constexpr double kDefaultDeltaTime = 1.0 / 20.0;
constexpr double kBypassFall = -0.02;
constexpr double kHover = 0.01;
constexpr double kPi = 3.14159265358979323846;

constexpr std::array<PlayerAuthInputData, 5> kAscend = {
    PlayerAuthInputData::Jumping, PlayerAuthInputData::JumpDown, PlayerAuthInputData::StartJumping,
    PlayerAuthInputData::JumpPressedRaw, PlayerAuthInputData::JumpCurrentRaw};
constexpr std::array<PlayerAuthInputData, 9> kDescend = {
    PlayerAuthInputData::Sneaking,      PlayerAuthInputData::Descend,       PlayerAuthInputData::WantDown,
    PlayerAuthInputData::WantDownSlow,  PlayerAuthInputData::SneakDown,     PlayerAuthInputData::PersistSneak,
    PlayerAuthInputData::StartSneaking, PlayerAuthInputData::SneakPressedRaw, PlayerAuthInputData::SneakCurrentRaw};

template <size_t Size>
bool anyFlag(const PlayerAuthInputPacket &packet, const std::array<PlayerAuthInputData, Size> &flags) {
    return std::any_of(flags.begin(), flags.end(), [&packet](PlayerAuthInputData flag) {
        return packet.hasInputFlag(static_cast<int32_t>(flag));
    });
}

class Fly final : public Module {
public:
    Fly()
        : Module({"fly", "Fly", ModuleCategory::Movement, "Motion-based flight with configurable speed."}),
          verticalSpeed_(decimal("vertical_speed", "Vertical Speed", 1.0, 0.1, 20.0, 0.1)),
          horizontalSpeed_(decimal("horizontal_speed", "Horizontal Speed", 1.0, 0.1, 20.0, 0.1)),
          bypass_(toggle("bypass", "Lifeboat Bypass", false)) {
        setArrayInfo({"horizontal_speed"});
        setForm(chat::gray() + "Fly provides motion-based flight with configurable movement speed.\n"
                               "Shortcuts: /fly on, /fly off",
                false);
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
    }

    void onEnable(ModuleContext &) override {
        lastUpdate_.reset();
    }

private:
    static bool canOccupy(ModuleContext &context, const CombatVec &position) {
        const double feet = position.y - kEyeHeight;
        for (const double x : {position.x - kPlayerRadius, position.x + kPlayerRadius}) {
            for (const double y : {feet + 0.01, feet + kPlayerHeight}) {
                for (const double z : {position.z - kPlayerRadius, position.z + kPlayerRadius}) {
                    if (solidAt(context, {x, y, z})) {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    static CombatVec moveAxis(ModuleContext &context, CombatVec position, int axis, double delta) {
        if (moduleEnabled(context, "phase") && phaseVerticalAllowed(context)) {
            (axis == 0 ? position.x : axis == 1 ? position.y : position.z) += delta;
            return position;
        }
        const int steps = static_cast<int>(std::ceil(std::abs(delta) / kSweepStep));
        if (steps < 1) {
            return position;
        }
        const double increment = delta / steps;
        for (int step = 0; step < steps; ++step) {
            CombatVec next = position;
            (axis == 0 ? next.x : axis == 1 ? next.y : next.z) += increment;
            if (!canOccupy(context, next)) {
                break;
            }
            position = next;
        }
        return position;
    }

    bool apply(ModuleContext &context, PlayerAuthInputPacket &packet) {
        const auto now = Clock::now();
        double deltaTime = kDefaultDeltaTime;
        if (lastUpdate_) {
            deltaTime = std::chrono::duration<double>(now - *lastUpdate_).count();
            if (deltaTime <= 0.0) {
                deltaTime = kDefaultDeltaTime;
            }
        }
        lastUpdate_ = now;
        const bool ascend = anyFlag(packet, kAscend);
        const bool descend = anyFlag(packet, kDescend);
        const double verticalStep = std::max(verticalSpeed_.value() * deltaTime, 0.0);
        double verticalDelta = 0.0;
        if (ascend) {
            verticalDelta = verticalStep;
        } else if (descend) {
            verticalDelta = -verticalStep;
        } else if (bypass_.value()) {
            verticalDelta = kBypassFall;
        }
        const auto &player = context.world().player();
        const double moveX = packet.mMotionX;
        const double moveZ = packet.mMotionY;
        const double yaw = player.yaw * kPi / 180.0;
        double worldX = moveX * std::cos(yaw) - moveZ * std::sin(yaw);
        double worldZ = moveZ * std::cos(yaw) + moveX * std::sin(yaw);
        const double horizontalDelta = std::max(horizontalSpeed_.value() * deltaTime, 0.0);
        const double length = std::hypot(worldX, worldZ);
        if (length > 1.0) {
            worldX /= length;
            worldZ /= length;
        }
        alternate_ = !alternate_;
        double hover = alternate_ ? kHover : -kHover;
        if (verticalDelta != 0.0) {
            hover = 0.0;
        }
        const CombatVec position = toCombatVec(player.position);
        CombatVec next = moveAxis(context, position, 1, verticalDelta + hover);
        next = moveAxis(context, next, 0, worldX * horizontalDelta);
        next = moveAxis(context, next, 2, worldZ * horizontalDelta);
        if (next.x == position.x && next.y == position.y && next.z == position.z) {
            return false;
        }
        const CombatVec delta = next - position;
        packet.mPosition = {static_cast<float>(next.x), static_cast<float>(next.y), static_cast<float>(next.z)};
        packet.mDelta = {static_cast<float>(delta.x), static_cast<float>(delta.y), static_cast<float>(delta.z)};
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
        move.mPosition = packet.mPosition;
        move.mRotation = {player.pitch, player.yaw, player.headYaw};
        move.mMode = MovePlayerMode::Normal;
        move.mOnGround = false;
        context.sendToPlayer(move);
        return true;
    }

    DecimalSetting &verticalSpeed_;
    DecimalSetting &horizontalSpeed_;
    ToggleSetting &bypass_;
    std::optional<Clock::time_point> lastUpdate_;
    bool alternate_ = false;
};

SOLAR_MODULE(Fly);

}
}
