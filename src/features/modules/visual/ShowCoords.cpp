#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/GameRulesChangedPacket.h"

#include <string>

namespace solar {
namespace {

const std::string kShowCoordinates = "showcoordinates";

void sendRule(ModuleContext &context, bool value) {
    ChangedGameRuleData rule;
    rule.mName = kShowCoordinates;
    rule.mEditable = false;
    rule.mType = ChangedGameRuleType::Bool;
    rule.mBoolValue = value;
    GameRulesChangedPacket packet;
    packet.mGameRules.push_back(rule);
    context.sendToPlayer(packet);
}

class ShowCoords final : public Module {
public:
    ShowCoords()
        : Module({"show_coords", "ShowCoords", ModuleCategory::Visual, "Shows your coordinates on screen."}) {
        onServerPacket<GameRulesChangedPacket>([](GameRulesChangedPacket &packet, PacketEvent &event) {
            for (auto &rule : packet.mGameRules) {
                if (rule.mName == kShowCoordinates && !rule.mBoolValue) {
                    rule.mBoolValue = true;
                    event.markModified();
                }
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        sendRule(context, true);
    }

    void onDisable(ModuleContext &context) override {
        sendRule(context, false);
    }
};

SOLAR_MODULE(ShowCoords);

}
}
