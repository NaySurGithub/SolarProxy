#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <cstdint>

namespace solar {
namespace {

BlockPos blockPos(const Vector3i &position) {
    return {position.x, position.y, position.z};
}

class InstaBreak final : public Module {
public:
    InstaBreak()
        : Module({"insta_break", "InstaBreak", ModuleCategory::World,
                  "Finishes a manual block break instantly instead of waiting out the timer."}) {
        setForm(chat::gray() + "Finishes a manual block break instantly instead of waiting out the timer.\n" +
                chat::red() + "Only works where the server trusts the client break progress.",
                true);
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (apply(event.context(), packet)) {
                event.markModified();
            }
        });
        onClientPacket<PlayerActionPacket>([](PlayerActionPacket &packet, PacketEvent &event) {
            if (packet.mAction != PlayerActionType::StartBreak ||
                replaceableBlock(event.context().blocks(), blockPos(packet.mBlockPosition))) {
                return;
            }
            packet.mAction = PlayerActionType::BlockPredictDestroy;
            event.markModified();
        });
    }

    void onDisable(ModuleContext &) override {
        pending_ = false;
    }

private:
    bool apply(ModuleContext &context, PlayerAuthInputPacket &input) {
        if (moduleEnabled(context, "disabler") && moduleSetting(context, "disabler", "mode") == "oomph") {
            pending_ = false;
            return false;
        }
        const bool fire = pending_ && input.mTick > pendingTick_;
        const auto position = pendingPosition_;
        const auto face = pendingFace_;
        if (fire) {
            pending_ = false;
            addInputFlag(input, PlayerAuthInputData::PerformBlockActions);
            for (const auto type : {PlayerActionType::BlockContinueDestroy, PlayerActionType::BlockPredictDestroy}) {
                PlayerBlockActionData action;
                action.mAction = type;
                action.mBlockPosition = position;
                action.mFace = face;
                input.mPlayerActions.push_back(action);
            }
        }
        const size_t count = input.mPlayerActions.size() - (fire ? 2 : 0);
        for (size_t index = 0; index < count; ++index) {
            const auto &action = input.mPlayerActions[index];
            if (action.mAction != PlayerActionType::StartBreak ||
                replaceableBlock(context.blocks(), blockPos(action.mBlockPosition))) {
                continue;
            }
            if (fire && blockPos(action.mBlockPosition) == blockPos(position)) {
                continue;
            }
            pending_ = true;
            pendingPosition_ = action.mBlockPosition;
            pendingFace_ = action.mFace;
            pendingTick_ = input.mTick;
        }
        return fire;
    }

    bool pending_ = false;
    Vector3i pendingPosition_{};
    int32_t pendingFace_ = 0;
    int64_t pendingTick_ = 0;
};

SOLAR_MODULE(InstaBreak);

}
}
