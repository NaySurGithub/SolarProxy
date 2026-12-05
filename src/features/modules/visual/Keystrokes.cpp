#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <initializer_list>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kClickWindow = std::chrono::seconds(1);
constexpr auto kClickGlow = std::chrono::milliseconds(100);
constexpr size_t kCpsWidth = 2;
constexpr int kMaximumCps = 99;

bool anyFlag(const PlayerAuthInputPacket &packet, std::initializer_list<PlayerAuthInputData> flags) {
    return std::any_of(flags.begin(), flags.end(), [&packet](PlayerAuthInputData flag) {
        return packet.hasInputFlag(static_cast<int32_t>(flag));
    });
}

class Keystrokes final : public Module {
public:
    Keystrokes()
        : Module({"keystrokes", "Keystrokes", ModuleCategory::Visual,
                  "Shows the movement keys, the mouse buttons and your clicks per second"}),
          color_(choice("color", "Color", {"Orange", "Red", "Yellow", "Green", "Blue", "Purple", "Pink", "White"}, "Orange")),
          positionX_(integer("pos_x", "Position X", 0, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", HudChannel::kGridRows - 1, 0, HudChannel::kGridRows - 1)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &) {
            using Flag = PlayerAuthInputData;
            forward_ = anyFlag(packet, {Flag::Up, Flag::UpLeft, Flag::UpRight});
            back_ = anyFlag(packet, {Flag::Down, Flag::DownLeft, Flag::DownRight});
            left_ = anyFlag(packet, {Flag::Left, Flag::UpLeft, Flag::DownLeft});
            right_ = anyFlag(packet, {Flag::Right, Flag::UpRight, Flag::DownRight});
            jump_ = anyFlag(packet, {Flag::JumpDown, Flag::Jumping});
            if (packet.hasInputFlag(static_cast<int32_t>(Flag::MissedSwing))) {
                leftClicks_.push_back(Clock::now());
            }
            if (packet.mHasItemUseTransaction || packet.hasInputFlag(static_cast<int32_t>(Flag::PerformItemInteraction))) {
                rightClicks_.push_back(Clock::now());
            }
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (clientAttackTarget(event.context(), packet) != nullptr) {
                leftClicks_.push_back(Clock::now());
            }
        });
    }

    void onEnable(ModuleContext &) override {
        forward_ = back_ = left_ = right_ = jump_ = false;
        leftClicks_.clear();
        rightClicks_.clear();
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Keystrokes);
    }

    void onTick(ModuleContext &context) override {
        auto &hud = context.automation().hud;
        if (moduleEnabled(context, "ghost")) {
            hud.hide(HudSection::Keystrokes);
            return;
        }
        const auto now = Clock::now();
        forget(leftClicks_, now);
        forget(rightClicks_, now);
        std::string section = "@k" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += forward_ ? 'W' : HudChannel::kHidden;
        section += left_ ? 'A' : HudChannel::kHidden;
        section += back_ ? 'S' : HudChannel::kHidden;
        section += right_ ? 'D' : HudChannel::kHidden;
        section += jump_ ? 'J' : HudChannel::kHidden;
        section += glowing(leftClicks_, now) ? 'L' : HudChannel::kHidden;
        section += glowing(rightClicks_, now) ? 'R' : HudChannel::kHidden;
        section += cps(leftClicks_);
        section += cps(rightClicks_);
        const auto &colors = color_.options();
        section += static_cast<char>('a' + std::distance(colors.begin(), std::find(colors.begin(), colors.end(), color_.value())));
        hud.set(HudSection::Keystrokes, section);
    }

private:
    static void forget(std::deque<Clock::time_point> &clicks, Clock::time_point now) {
        while (!clicks.empty() && now - clicks.front() > kClickWindow) {
            clicks.pop_front();
        }
    }

    static bool glowing(const std::deque<Clock::time_point> &clicks, Clock::time_point now) {
        return !clicks.empty() && now - clicks.back() < kClickGlow;
    }

    static std::string cps(const std::deque<Clock::time_point> &clicks) {
        const int count = std::min(kMaximumCps, static_cast<int>(clicks.size()));
        return chat::code('f') + HudChannel::text(std::to_string(count), kCpsWidth);
    }

    ChoiceSetting &color_;
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    bool forward_ = false;
    bool back_ = false;
    bool left_ = false;
    bool right_ = false;
    bool jump_ = false;
    std::deque<Clock::time_point> leftClicks_;
    std::deque<Clock::time_point> rightClicks_;
};

SOLAR_MODULE(Keystrokes);

}
}
