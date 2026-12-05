#include "solar/core/ChatStyle.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Notifications.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/ActorEventPacket.h"

#include <map>
#include <string>

namespace solar {
namespace {

constexpr uint8_t kTotemEvent = 65;
constexpr uint8_t kDeathEvent = 3;

class PopCounter final : public Module {
public:
    PopCounter()
        : Module({"pop_counter", "PopCounter", ModuleCategory::Combat,
                  "Counts the totems your opponents pop and tells you when they die.", false, {"pops"}}),
          notifications_(toggle("notifications", "Notifications", true)),
          chat_(toggle("chat", "Chat Messages", false)),
          deaths_(toggle("deaths", "Announce Deaths", true)) {
        notifications_.setHint("A card for each pop");
        chat_.setHint("Also write each pop in the chat");
        deaths_.setHint("Say how many totems a player popped when they die");
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId != kTotemEvent && packet.mEventId != kDeathEvent) {
                return;
            }
            auto &context = event.context();
            if (packet.mRuntimeActorId == context.world().player().runtimeId) {
                return;
            }
            const auto *entity = context.world().entity(packet.mRuntimeActorId);
            if (entity == nullptr || !entity->isPlayer()) {
                return;
            }
            const auto name = playerName(*entity);
            if (packet.mEventId == kTotemEvent) {
                popped(context, name);
            } else {
                died(context, name);
            }
        });
    }

    void onEnable(ModuleContext &) override {
        pops_.clear();
    }

private:
    static std::string withoutCodes(const std::string &text) {
        std::string result;
        for (size_t index = 0; index < text.size(); ++index) {
            if (static_cast<unsigned char>(text[index]) == 0xC2 && index + 1 < text.size() &&
                static_cast<unsigned char>(text[index + 1]) == 0xA7) {
                index += 2;
                continue;
            }
            result += text[index];
        }
        return result;
    }

    static std::string playerName(const Entity &entity) {
        const auto name = withoutCodes(entity.name.empty() ? entity.nameTag : entity.name);
        return name.empty() ? std::string("Player") : name;
    }

    static std::string popsText(const ModuleContext &context, int count) {
        return trf(context, count == 1 ? "{0} totem" : "{0} totems", {std::to_string(count)});
    }

    void popped(ModuleContext &context, const std::string &name) {
        const int count = ++pops_[name];
        if (notifications_.value()) {
            notify(context, name, trf(context, "Popped {0}", {popsText(context, count)}));
        }
        if (chat_.value()) {
            context.message(trf(context, "{0} popped {1}", {chat::code('6') + name + chat::gray(), chat::code('c') + popsText(context, count)}));
        }
    }

    void died(ModuleContext &context, const std::string &name) {
        const auto found = pops_.find(name);
        if (found == pops_.end()) {
            return;
        }
        const int count = found->second;
        pops_.erase(found);
        if (!deaths_.value()) {
            return;
        }
        if (notifications_.value()) {
            notify(context, name, trf(context, "Died after popping {0}", {popsText(context, count)}));
        }
        if (chat_.value()) {
            context.message(trf(context, "{0} died after popping {1}",
                                {chat::code('6') + name + chat::gray(), chat::code('c') + popsText(context, count)}));
        }
    }

    ToggleSetting &notifications_;
    ToggleSetting &chat_;
    ToggleSetting &deaths_;
    std::map<std::string, int> pops_;
};

SOLAR_MODULE(PopCounter);

}
}
