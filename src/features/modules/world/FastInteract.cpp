#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"

#include <cstdint>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int64_t kWindowTicks = 4;
constexpr int64_t kCycleTicks = 20;
constexpr int32_t kCreativeSpectator = 6;

bool due(int speed, int64_t tick) {
    if (speed >= kCycleTicks) {
        return true;
    }
    if (speed < 1) {
        return false;
    }
    return static_cast<uint64_t>(speed) > static_cast<uint64_t>(speed) * static_cast<uint64_t>(tick) % kCycleTicks;
}

class FastInteract final : public Module {
public:
    FastInteract()
        : Module({"fast_interact", "FastInteract", ModuleCategory::World,
                  "Removes the delay the client applies between interactions.", false, {"fastplace", "fi"}}),
          speed_(integer("speed", "Speed", 5, 1, 20)) {
        setUsages({"<speed>"});
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickBlock)) {
                window_ = event.context().world().player().tick + kWindowTicks;
            }
        });
    }

    void onDisable(ModuleContext &) override {
        window_ = 0;
    }

    void onTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        const int64_t tick = player.tick;
        const int64_t window = window_;
        if (window != 0 && tick > window) {
            window_ = 0;
        }
        if (window == 0 || tick > window || !due(speed_.value(), tick) || player.gameMode < 0) {
            return;
        }
        SetPlayerGameTypePacket spectator;
        spectator.mGamemode = kCreativeSpectator;
        context.sendToPlayer(spectator);
        SetPlayerGameTypePacket restore;
        restore.mGamemode = player.gameMode;
        context.sendToPlayer(restore);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        int speed = 0;
        try {
            size_t used = 0;
            speed = std::stoi(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return false;
        }
        host->setSetting(*this, speed_, std::to_string(speed));
        context.message(chat::code('6') + trf(context, "{0} Speed has been set to {1}!", {"FastInteract", chat::code('f') + speed_.valueText() + chat::code('6')}));
        return true;
    }

private:
    IntegerSetting &speed_;
    int64_t window_ = 0;
};

SOLAR_MODULE(FastInteract);

}
}
