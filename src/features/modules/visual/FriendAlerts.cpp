#include "solar/core/ChatStyle.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"

#include <algorithm>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int32_t kStayTicks = 60;
constexpr int32_t kFadeOutTicks = 10;

SetTitlePacket title(SetTitlePacket::Type type, std::string text) {
    SetTitlePacket packet;
    packet.mType = type;
    packet.mText = std::move(text);
    packet.mFadeInTime = 0;
    packet.mStayTime = kStayTicks;
    packet.mFadeOutTime = kFadeOutTicks;
    return packet;
}

class FriendAlerts final : public Module {
public:
    FriendAlerts()
        : Module({"friend_alerts", "FriendAlerts", ModuleCategory::Visual, "Alerts you when a friend joins."}) {
        onServerPacket<PlayerListPacket>([](PlayerListPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            std::vector<std::string> names;
            for (const auto &entry : packet.mEntries) {
                if (entry.mAction == PlayerListPacket::Action::Add && context.friends().contains(entry.mName)) {
                    names.push_back(entry.mName);
                }
            }
            if (names.empty()) {
                return;
            }
            std::sort(names.begin(), names.end());
            std::string joined;
            for (const auto &name : names) {
                joined += (joined.empty() ? "" : ", ") + name;
            }
            context.sendToPlayer(title(SetTitlePacket::Type::Times, {}));
            context.sendToPlayer(title(SetTitlePacket::Type::Title, chat::code('6') + tr(context, "Friend joined")));
            context.sendToPlayer(title(SetTitlePacket::Type::Subtitle, chat::code('f') + joined));
        });
    }
};

SOLAR_MODULE(FriendAlerts);

}
}
