#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <chrono>
#include <random>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMaximumChatLength = 512;
constexpr size_t kMaximumMessagesLength = 256;
constexpr char kSeparator = '|';
constexpr char kSuffixAlphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789";

std::vector<std::string> splitMessages(const std::string &text) {
    std::vector<std::string> messages;
    std::string current;
    const auto flush = [&] {
        const auto first = current.find_first_not_of(' ');
        const auto last = current.find_last_not_of(' ');
        if (first != std::string::npos) {
            messages.push_back(current.substr(first, last - first + 1));
        }
        current.clear();
    };
    for (const char character : text) {
        if (character == kSeparator) {
            flush();
        } else {
            current += character;
        }
    }
    flush();
    return messages;
}

class Spammer final : public Module {
public:
    Spammer()
        : Module({"spammer", "Spammer", ModuleCategory::Misc, "Sends chat messages repeatedly"}),
          messages_(text("messages", "Messages", "Solar Proxy on top!", kMaximumMessagesLength)),
          delay_(decimal("delay", "Delay (s)", 3.0, 0.5, 60.0, 0.5)),
          order_(choice("order", "Order", {"Sequential", "Random"}, "Sequential")),
          suffix_(toggle("random_suffix", "Random Suffix", true)),
          suffixLength_(integer("suffix_length", "Suffix Length", 4, 1, 16)) {
        setUsages({"<message...>"});
        setForm(chat::gray() + "Spammer sends your messages to the chat in a loop.\n" + chat::gray() +
                    "Separate several messages with " + chat::code('6') + "|" + chat::gray() + ".\n" +
                    chat::gray() + "Random Suffix helps against the server's duplicate message filter.\n" +
                    chat::gray() + "Shortcuts: " + chat::code('6') + ".spammer <message>" + chat::gray() + ", " +
                    chat::code('6') + ".spammer off",
                false);
    }

    void onEnable(ModuleContext &context) override {
        index_ = 0;
        next_ = Clock::now();
        if (splitMessages(messages_.value()).empty()) {
            context.message(chat::red() + trf(context, "{0} has no message to send.", {"Spammer"}));
        }
    }

    void onSettingsChanged(ModuleContext &) override {
        index_ = 0;
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        if (now < next_) {
            return;
        }
        next_ = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(delay_.value()));

        const auto messages = splitMessages(messages_.value());
        if (messages.empty()) {
            return;
        }
        std::string message;
        if (order_.value() == "Random") {
            message = messages[std::uniform_int_distribution<size_t>(0, messages.size() - 1)(random_)];
        } else {
            message = messages[index_ % messages.size()];
            index_ = (index_ + 1) % messages.size();
        }
        if (suffix_.value()) {
            message += ' ' + randomSuffix();
        }
        if (message.size() > kMaximumChatLength) {
            message.resize(kMaximumChatLength);
        }
        context.sendChat(message);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        std::string message;
        for (const auto &argument : arguments) {
            if (!message.empty()) {
                message += ' ';
            }
            message += argument;
        }
        if (message.empty() || message.size() > kMaximumMessagesLength) {
            return false;
        }
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, messages_, message);
            host->setEnabled(*this, true);
        }
        context.message(chat::code('6') + trf(context, "{0} is now sending {1}!", {"Spammer", chat::code('6') + message}));
        return true;
    }

private:
    std::string randomSuffix() {
        std::uniform_int_distribution<size_t> pick(0, sizeof(kSuffixAlphabet) - 2);
        std::string suffix;
        for (int i = 0; i < suffixLength_.value(); ++i) {
            suffix += kSuffixAlphabet[pick(random_)];
        }
        return suffix;
    }

    TextSetting &messages_;
    DecimalSetting &delay_;
    ChoiceSetting &order_;
    ToggleSetting &suffix_;
    IntegerSetting &suffixLength_;
    size_t index_ = 0;
    Clock::time_point next_{};
    std::mt19937 random_{std::random_device{}()};
};

SOLAR_MODULE(Spammer);

}
}
