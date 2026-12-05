#include "solar/game/world/BlockActions.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>

namespace solar {
namespace {

constexpr double kMinimumLevel = 0.1;
constexpr double kMaximumLevel = 1.6;
constexpr double kRuntimeMaximumLevel = 1.61;

class AntiCrystal final : public Module {
public:
    AntiCrystal()
        : Module({"anti_crystal", "AntiCrystal", ModuleCategory::Combat, "toggle anti crystal", false, {"acryst"}}),
          level_(decimal("y_level", "Y Level", 1.0, kMinimumLevel, kMaximumLevel, 0.1)) {
        onLateClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            const float offset = this->offset();
            packet.mPosition.y -= offset;
            if (packet.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformItemInteraction))) {
                packet.mItemUseTransaction.mPlayerPosition.y -= offset;
            }
            event.markModified();
        });
        onLateClientPacket<MovePlayerPacket>([this](MovePlayerPacket &packet, PacketEvent &event) {
            packet.mPosition.y -= offset();
            event.markModified();
        });
        onLateClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            switch (packet.mTransactionType) {
            case InventoryTransactionType::ItemUse:
            case InventoryTransactionType::ItemUseOnEntity:
                packet.mPlayerPosition.y -= offset();
                break;
            case InventoryTransactionType::ItemRelease:
                packet.mHeadPosition.y -= offset();
                break;
            default:
                return;
            }
            event.markModified();
        });
    }

private:
    float offset() const {
        return static_cast<float>(std::clamp(level_.value(), kMinimumLevel, kRuntimeMaximumLevel));
    }

    DecimalSetting &level_;
};

SOLAR_MODULE(AntiCrystal);

}
}
