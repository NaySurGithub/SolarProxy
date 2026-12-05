#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/CorrectPlayerMovePredictionPacket.h"
#include "Protocol/Packets/DeathInfoPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds kRespawnSuspend{3};
constexpr std::chrono::seconds kDimensionSuspend{1};
constexpr std::chrono::seconds kPearlLandSuspend{1};
constexpr std::chrono::seconds kPearlFlightLimit{10};
constexpr std::chrono::milliseconds kFlightSuspend{500};
const std::string kEnderPearl = "minecraft:ender_pearl";
constexpr int kInstaBreakContinues = 32;
constexpr uint8_t kDeathEvent = 3;
constexpr uint8_t kInstantDeathEvent = 61;
const std::string kLifeboat = "lifeboat";
const std::string kOomph = "oomph";

constexpr std::array<const char *, 15> kMovementModules = {
    "creative_fly", "fly",       "boat_fly", "jetpack",     "phase",      "spider", "step",    "ice_speed",
    "jump_boost",   "bunny_hop", "air_jump",    "auto_elytra", "water_walk", "speed",  "free_cam"};

bool enabled(ModuleContext &context, const char *id) {
    return moduleEnabled(context, id);
}

class Disabler final : public Module {
public:
    Disabler()
        : Module({"disabler", "Disabler", ModuleCategory::Misc, "Works around movement and combat checks."}),
          mode_(choice("mode", "Mode", {kLifeboat, kOomph}, kLifeboat)) {
        setArrayInfo({"mode"});
        setUsages({"<lifeboat|oomph>"});
        setForm({}, false);
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &) {
            if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir)) {
                thrown(packet.mItemInHand);
            }
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (packet.mHasItemUseTransaction &&
                packet.mItemUseTransaction.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir)) {
                thrown(packet.mItemUseTransaction.mItemInHand);
            }
            const auto result = apply(event.context(), packet);
            if (result == Result::Cancel) {
                event.cancel();
            } else if (result == Result::Modified) {
                event.markModified();
            }
        });
        onServerPacket<CorrectPlayerMovePredictionPacket>([this](CorrectPlayerMovePredictionPacket &, PacketEvent &event) {
            if (bypassActive(event.context())) {
                event.cancel();
            }
        });
        onServerPacket<MovePlayerPacket>([this](MovePlayerPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (static_cast<uint64_t>(packet.mRuntimeActorId) != context.world().player().runtimeId) {
                return;
            }
            if (pearlUntil_ && packet.mMode != MovePlayerMode::HeadRotation) {
                pearlUntil_.reset();
                suspend(kPearlLandSuspend);
            }
            if (bypassActive(context) ||
                (enabled(context, "no_respawn") && lifeboat() && !suspended(context))) {
                event.cancel();
            }
        });
        onServerPacket<RespawnPacket>([this](RespawnPacket &, PacketEvent &event) {
            dead_ = false;
            if (!enabled(event.context(), "no_respawn")) {
                suspend(kRespawnSuspend);
            }
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) {
            suspend(kDimensionSuspend);
        });
        onServerPacket<SetPlayerGameTypePacket>([this](SetPlayerGameTypePacket &, PacketEvent &) {
            suspend(kDimensionSuspend);
        });
        onServerPacket<DeathInfoPacket>([this](DeathInfoPacket &, PacketEvent &) {
            dead_ = true;
        });
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId == event.context().world().player().runtimeId &&
                (packet.mEventId == kDeathEvent || packet.mEventId == kInstantDeathEvent)) {
                dead_ = true;
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        context.automation().disablerJumpInput = nullptr;
        context.automation().oomphTick = 0;
        dead_ = false;
        pearlUntil_.reset();
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.empty()) {
            return false;
        }
        std::string mode = arguments.front();
        std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (mode != kLifeboat && mode != kOomph) {
            return false;
        }
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, mode_, mode);
            host->setEnabled(*this, true);
        }
        context.message(chat::code('6') + trf(context, "{0} has been set to {1}!", {"Disabler", chat::code('6') + mode}));
        return true;
    }

private:
    enum class Result {
        Forward,
        Modified,
        Cancel
    };

    bool lifeboat() const {
        return mode_.value() == kLifeboat;
    }

    void thrown(const ItemStack &item) {
        if (itemIdentifier(item) == kEnderPearl) pearlUntil_ = Clock::now() + kPearlFlightLimit;
    }

    void suspend(Clock::duration duration) {
        suspendUntil_ = std::max(suspendUntil_, Clock::now() + duration);
    }

    bool suspended(ModuleContext &context) const {
        const bool dead = dead_ && !enabled(context, "no_respawn");
        return dead || Clock::now() < suspendUntil_ || (pearlUntil_ && Clock::now() < *pearlUntil_) ||
               Clock::now() - context.teleporter().lastFlight() < kFlightSuspend;
    }

    static bool movementActive(ModuleContext &context) {
        return std::any_of(kMovementModules.begin(), kMovementModules.end(), [&context](const char *id) {
            return enabled(context, id);
        });
    }

    bool bypassActive(ModuleContext &context) const {
        return lifeboat() && !suspended(context) && movementActive(context);
    }

    Result apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        context.automation().disablerJumpInput = nullptr;
        if (lifeboat()) {
            context.automation().oomphTick = 0;
            if (suspended(context) || !movementActive(context)) {
                return Result::Forward;
            }
            const bool jumped = input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StartJumping));
            oscillate(input);
            if (!jumped && input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::StartJumping))) {
                context.automation().disablerJumpInput = &input;
            }
            input.mTick = 0;
            return Result::Modified;
        }
        bool modified = false;
        const bool killAura = enabled(context, "kill_aura");
        if (killAura) {
            input.mTick = oomphTick(context, input.mTick);
            modified = true;
        } else {
            context.automation().oomphTick = 0;
        }
        if (enabled(context, "insta_break") && instaBreak(input)) {
            modified = true;
        }
        if (enabled(context, "speed") && burst(context, input, killAura)) {
            return Result::Cancel;
        }
        return modified ? Result::Modified : Result::Forward;
    }

    static void oscillate(PlayerAuthInputPacket &input) {
        const int64_t cycle = input.mTick % 3;
        const float progress = static_cast<float>(cycle) / 3.0f;
        const float target = progress >= 0.5f ? -0.02f : 0.02f;
        input.mPosition.y += target * progress;
        input.mDelta.y = -(1.0f / 3.0f);
        if (cycle == 0) {
            addInputFlag(input, PlayerAuthInputData::StartJumping);
        }
        addInputFlag(input, PlayerAuthInputData::Jumping);
    }

    static bool instaBreak(PlayerAuthInputPacket &input) {
        for (const auto &action : input.mPlayerActions) {
            if (action.mAction != PlayerActionType::StartBreak) {
                continue;
            }
            const auto position = action.mBlockPosition;
            const auto face = action.mFace;
            std::vector<PlayerBlockActionData> actions;
            actions.reserve(kInstaBreakContinues + 2);
            const auto push = [&actions, &position, face](PlayerActionType type) {
                PlayerBlockActionData data;
                data.mAction = type;
                data.mBlockPosition = position;
                data.mFace = face;
                actions.push_back(data);
            };
            push(PlayerActionType::StartBreak);
            for (int index = 0; index < kInstaBreakContinues; ++index) {
                push(PlayerActionType::BlockContinueDestroy);
            }
            push(PlayerActionType::StopBreak);
            addInputFlag(input, PlayerAuthInputData::PerformBlockActions);
            input.mPlayerActions = std::move(actions);
            return true;
        }
        return false;
    }

    bool burst(ModuleContext &context, const PlayerAuthInputPacket &input, bool killAura) {
        const float moved = input.mMotionX * input.mMotionX + input.mMotionY * input.mMotionY;
        const float delta = input.mDelta.x * input.mDelta.x + input.mDelta.y * input.mDelta.y +
                            input.mDelta.z * input.mDelta.z;
        if (moved <= 0.000001f && delta <= 0.000001f) {
            return false;
        }
        int64_t tick = input.mTick;
        if (killAura) {
            tick = oomphTick(context, tick);
        } else if (tick == 0) {
            tick = std::max<int64_t>(1, context.world().player().tick);
        }
        const int size = std::max(1, static_cast<int>(std::lround(moduleNumber(context, "speed", "amount", 1.0))));
        for (int index = 0; index < size; ++index) {
            auto clone = input;
            clone.mTick = tick;
            if (index > 0) {
                removeInputFlag(clone, PlayerAuthInputData::PerformItemInteraction);
                removeInputFlag(clone, PlayerAuthInputData::PerformItemStackRequest);
                removeInputFlag(clone, PlayerAuthInputData::PerformBlockActions);
                clone.mHasItemUseTransaction = false;
                clone.mHasItemStackRequest = false;
                clone.mPlayerActions.clear();
            }
            context.sendToServer(clone);
        }
        return true;
    }

    ChoiceSetting &mode_;
    Clock::time_point suspendUntil_{};
    bool dead_ = false;
    std::optional<Clock::time_point> pearlUntil_;
};

SOLAR_MODULE(Disabler);

}
}
