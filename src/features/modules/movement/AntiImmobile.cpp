#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/UpdateClientInputLocksPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr int32_t kLockMovement = 1 << 2;
constexpr int32_t kLockLateralMovement = 1 << 4;
constexpr int32_t kLockSneak = 1 << 5;
constexpr int32_t kLockJump = 1 << 6;
constexpr int32_t kLockMount = 1 << 7;
constexpr int32_t kLockDismount = 1 << 8;
constexpr int32_t kLockMoveForward = 1 << 9;
constexpr int32_t kLockMoveBackward = 1 << 10;
constexpr int32_t kLockMoveLeft = 1 << 11;
constexpr int32_t kLockMoveRight = 1 << 12;
constexpr int32_t kMovementLocks = kLockMovement | kLockLateralMovement | kLockSneak | kLockJump | kLockMount |
                                   kLockDismount | kLockMoveForward | kLockMoveBackward | kLockMoveLeft |
                                   kLockMoveRight;

void sendLocks(ModuleContext &context, int32_t locks) {
    UpdateClientInputLocksPacket packet;
    packet.mLockComponentData = locks;
    context.sendToPlayer(packet);
}

class AntiImmobile final : public Module {
public:
    AntiImmobile()
        : Module({"anti_immobile", "AntiImmobile", ModuleCategory::Movement, "Prevents server-side movement locks."}) {
        onServerPacket<UpdateClientInputLocksPacket>([](UpdateClientInputLocksPacket &packet, PacketEvent &event) {
            packet.mLockComponentData &= ~kMovementLocks;
            event.markModified();
        });
    }

    void onEnable(ModuleContext &context) override {
        sendLocks(context, context.world().player().inputLocks & ~kMovementLocks);
    }

    void onDisable(ModuleContext &context) override {
        sendLocks(context, context.world().player().inputLocks);
    }
};

SOLAR_MODULE(AntiImmobile);

}
}
