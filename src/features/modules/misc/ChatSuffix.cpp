#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/TextPacket.h"

namespace solar {
namespace {

constexpr size_t kMaximumChatLength = 512;

class ChatSuffix final : public Module {
public:
    ChatSuffix()
        : Module({"chat_suffix", "ChatSuffix", ModuleCategory::Misc, "Adds a suffix to every chat message you send"}) {
        onClientPacket<TextPacket>([this](TextPacket &packet, PacketEvent &event) {
            if (packet.mType != TextPacket::Type::Chat || suffix_.value().empty()) {
                return;
            }
            if (packet.mMessage.size() + suffix_.value().size() > kMaximumChatLength) {
                return;
            }
            packet.mMessage += suffix_.value();
            event.markModified();
        });
    }

private:
    TextSetting &suffix_ = text("suffix", "Suffix", " | Solar", 64);
};

SOLAR_MODULE(ChatSuffix);

}
}
