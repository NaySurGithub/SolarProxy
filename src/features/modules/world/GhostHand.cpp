#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Types/BlockDefinition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>

namespace solar {
namespace {

constexpr double kRange = 6.0;
constexpr double kRayStep = 0.02;
constexpr std::array<const char *, 10> kContainerSuffixes = {
    "chest", "barrel", "shulker_box", "hopper", "dispenser", "dropper", "furnace", "smoker", "brewing_stand", "crafter"};

bool isContainer(const std::string &name) {
    for (const auto *suffix : kContainerSuffixes) {
        const std::string tail = suffix;
        if (name.size() >= tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0) {
            return true;
        }
    }
    return false;
}

BlockPos blockAt(const CombatVec &point) {
    return {static_cast<int>(std::floor(point.x)), static_cast<int>(std::floor(point.y)),
            static_cast<int>(std::floor(point.z))};
}

int enteredFace(const BlockPos &from, const BlockPos &to) {
    if (to.x > from.x) {
        return 4;
    }
    if (to.x < from.x) {
        return 5;
    }
    if (to.y > from.y) {
        return 0;
    }
    if (to.y < from.y) {
        return 1;
    }
    if (to.z > from.z) {
        return 2;
    }
    return 3;
}

float clampUnit(double value) {
    return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

class GhostHand final : public Module {
public:
    GhostHand()
        : Module({"ghost_hand", "GhostHand", ModuleCategory::World,
                  "Opens the container behind the block you click, through walls.", false, {"gh"}}) {
        setForm(chat::gray() + "Right click a wall to open the container hidden behind it, up to 6 blocks away.\n" +
                    chat::gray() + "Shortcuts: " + chat::code('6') + ".ghosthand on" + chat::gray() + ", " +
                    chat::code('6') + ".ghosthand off",
                false);
        onClientPacket<InventoryTransactionPacket>([](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickBlock) &&
                retarget(event.context(), packet)) {
                event.markModified();
            }
        });
    }

private:
    static bool retarget(ModuleContext &context, InventoryTransactionPacket &packet) {
        const auto &blocks = context.blocks();
        const auto clicked = blocks.blockAt(packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z);
        if (clicked.found() && isContainer(clicked.state->name)) {
            return false;
        }
        const auto &player = context.world().player();
        const CombatVec eye = toCombatVec(player.position);
        const CombatVec direction = lookDirection(player.yaw, player.pitch);
        BlockPos previous = blockAt(eye);
        for (double travelled = kRayStep; travelled <= kRange; travelled += kRayStep) {
            const CombatVec point = eye + direction * travelled;
            const BlockPos position = blockAt(point);
            if (position == previous) {
                continue;
            }
            const BlockPos entered = previous;
            previous = position;
            const auto lookup = blocks.blockAt(position.x, position.y, position.z);
            if (!lookup.found() || !isContainer(lookup.state->name)) {
                continue;
            }
            packet.mBlockPosition = {position.x, position.y, position.z};
            packet.mBlockFace = enteredFace(entered, position);
            packet.mClickPosition = {clampUnit(point.x - position.x), clampUnit(point.y - position.y),
                                     clampUnit(point.z - position.z)};
            packet.mBlockDefinition = std::make_shared<BlockDefinition>(
                lookup.state->name, static_cast<int>(lookup.networkId), lookup.state->states);
            packet.mClientInteractPrediction = ItemUsePredictedResult::Success;
            return true;
        }
        return false;
    }
};

SOLAR_MODULE(GhostHand);

}
}
