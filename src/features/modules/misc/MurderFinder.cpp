#include "solar/core/ChatStyle.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Notifications.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"

#include <chrono>
#include <deque>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

const std::vector<std::string> kToolSuffixes = {"_sword", "_shovel", "_axe", "_pickaxe"};
const std::set<std::string> kProps = {"minecraft:feather",       "minecraft:golden_carrot", "minecraft:name_tag",
                                      "minecraft:carrot_on_a_stick", "minecraft:blaze_rod",  "minecraft:torch",
                                      "minecraft:redstone_torch", "minecraft:bone"};

std::string plainName(const std::string &name) {
    std::string plain;
    for (size_t index = 0; index < name.size(); ++index) {
        if (static_cast<unsigned char>(name[index]) == 0xC2 && index + 2 < name.size() &&
            static_cast<unsigned char>(name[index + 1]) == 0xA7) {
            index += 2;
            continue;
        }
        plain += name[index];
    }
    return plain;
}

bool murdererItem(const ItemStack &item) {
    const auto name = itemIdentifier(item);
    if (name.empty()) return false;
    for (const auto &suffix : kToolSuffixes) {
        if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
            return true;
        }
    }
    return kProps.count(name) != 0;
}

class MurderFinder final : public Module {
public:
    MurderFinder()
        : Module({"murder_finder", "MurderFinder", ModuleCategory::Misc, "Finds the murderer in Murder Mystery.", false,
                  {"murderer"}}),
          callout_(toggle("callout", "Callout", false)),
          delay_(integer("delay", "Callout Delay (ms)", 3100, 0, 5000)),
          messages_(text("messages", "Messages", "%s is the murderer!;i saw that %s!", 512)) {
        callout_.setHint("Also says who the murderer is in chat");
        messages_.setHint("Chat messages separated by ; where %s is the murderer's name");
        onServerPacket<AddPlayerPacket>([this](AddPlayerPacket &packet, PacketEvent &event) {
            check(event.context(), static_cast<uint64_t>(packet.mRuntimeActorId), packet.mUsername, packet.mHand);
        });
        onServerPacket<MobEquipmentPacket>([this](MobEquipmentPacket &packet, PacketEvent &event) {
            if (packet.mContainerId != 0) return;
            const auto runtimeId = static_cast<uint64_t>(packet.mRuntimeActorId);
            const auto *entity = event.context().world().entity(runtimeId);
            if (entity == nullptr || !entity->isPlayer()) return;
            check(event.context(), runtimeId, entity->name, packet.mItem);
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) { reset(); });
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

    void onTick(ModuleContext &context) override {
        const auto self = context.world().player().runtimeId;
        if (self != self_) {
            self_ = self;
            reset();
        }
        if (pending_.empty() || Clock::now() < nextCallout_) return;
        context.sendChat(pending_.front());
        pending_.pop_front();
        nextCallout_ = Clock::now() + std::chrono::milliseconds(delay_.value());
    }

private:
    void check(ModuleContext &context, uint64_t runtimeId, const std::string &name, const ItemStack &held) {
        if (runtimeId == context.world().player().runtimeId || !murdererItem(held) || !flagged_.insert(runtimeId).second) {
            return;
        }
        const auto shown = plainName(name);
        notify(context, "MurderFinder", trf(context, "{0} is the murderer ({1})", {shown, itemIdentifier(held)}));
        context.message(chat::red() + trf(context, "{0} is the murderer!", {chat::code('c') + shown + chat::red()}));
        if (!callout_.value()) return;
        std::vector<std::string> messages;
        std::string text = messages_.value();
        for (size_t start = 0; start <= text.size();) {
            const auto end = text.find(';', start);
            auto message = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!message.empty()) messages.push_back(message);
            if (end == std::string::npos) break;
            start = end + 1;
        }
        if (messages.empty()) return;
        auto message = messages[std::uniform_int_distribution<size_t>(0, messages.size() - 1)(random_)];
        for (auto at = message.find("%s"); at != std::string::npos; at = message.find("%s", at + shown.size())) {
            message.replace(at, 2, shown);
        }
        pending_.push_back(message);
    }

    void reset() {
        flagged_.clear();
        pending_.clear();
    }

    ToggleSetting &callout_;
    IntegerSetting &delay_;
    TextSetting &messages_;
    std::set<uint64_t> flagged_;
    std::deque<std::string> pending_;
    Clock::time_point nextCallout_{};
    uint64_t self_ = 0;
    std::mt19937 random_{std::random_device{}()};
};

SOLAR_MODULE(MurderFinder);

}
}
