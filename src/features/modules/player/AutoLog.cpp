#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/DisconnectPacket.h"

#include <cstdint>
#include <random>
#include <string>

namespace solar {
namespace {

Uuid randomUuid() {
    static thread_local std::mt19937_64 generator{std::random_device{}()};
    uint64_t most = generator();
    uint64_t least = generator();
    most = (most & ~0xF000ULL) | 0x4000ULL;
    least = (least & ~0xC000000000000000ULL) | 0x8000000000000000ULL;
    return {most, least};
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

class AutoLog final : public Module {
public:
    AutoLog()
        : Module({"auto_log", "AutoLog", ModuleCategory::Player, "toggle auto log"}),
          hearts_(decimal("hearts", "Hearts", 4.0, 0.5, 10.0, 0.5)),
          command_(text("command", "Command (empty = disconnect)", "", 256)) {
    }

    void onEnable(ModuleContext &) override {
        triggered_ = false;
    }

    void onDisable(ModuleContext &) override {
        triggered_ = false;
    }

    void onTick(ModuleContext &context) override {
        const double hearts = hearts_.value();
        const double health = context.world().player().health;
        if (hearts <= 0.0 || health <= 0.0 || health > hearts * 2.0) {
            triggered_ = false;
            return;
        }
        if (triggered_) {
            return;
        }
        triggered_ = true;
        auto command = trimmed(command_.value());
        if (command.empty()) {
            DisconnectPacket disconnect;
            disconnect.mReason = 0;
            disconnect.mMessageSkipped = false;
            disconnect.mKickMessage = "AutoLog: " + tr(context, "your health is too low.");
            disconnect.mFilteredMessage = disconnect.mKickMessage;
            context.sendToPlayer(disconnect);
            return;
        }
        if (command.front() != '/') {
            command = "/" + command;
        }
        CommandRequestPacket request;
        request.mCommand = command;
        request.mOrigin.mOrigin = CommandOriginType::Player;
        request.mOrigin.mUuid = randomUuid();
        request.mInternal = false;
        context.sendToServer(request);
        context.flushServer();
    }

private:
    DecimalSetting &hearts_;
    TextSetting &command_;
    bool triggered_ = false;
};

SOLAR_MODULE(AutoLog);

}
}
