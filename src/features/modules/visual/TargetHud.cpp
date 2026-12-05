#include "HudTarget.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kHitFlash = std::chrono::milliseconds(300);
constexpr size_t kNameWidth = 21;
constexpr size_t kHealthWidth = 10;
constexpr size_t kBarSegments = 20;
constexpr size_t kDistanceWidth = 8;

std::string field(char color, const std::string &value, size_t width) {
    const auto code = chat::code(color);
    return code + HudChannel::text(value, width - code.size());
}
std::string number(double value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%.1f", value);
    std::string text = buffer;
    if (text.size() > 2 && text.compare(text.size() - 2, 2, ".0") == 0) {
        text.resize(text.size() - 2);
    }
    return text;
}

class TargetHud final : public Module {
public:
    TargetHud()
        : Module({"target_hud", "TargetHUD", ModuleCategory::Visual,
                  "Shows the name, health and distance of the entity you are fighting"}),
          positionX_(integer("pos_x", "Position X", HudChannel::kGridColumns / 2, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", HudChannel::kGridRows / 2 + 1, 0, HudChannel::kGridRows - 1)) {
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *entity = clientAttackTarget(event.context(), packet)) {
                target_.hit(*entity);
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        target_.reset(context);
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Target);
    }

    void onTick(ModuleContext &context) override {
        auto &hud = context.automation().hud;
        const auto *entity = target_.current(context);
        if (entity == nullptr || moduleEnabled(context, "ghost")) {
            hud.hide(HudSection::Target);
            return;
        }
        const auto now = Clock::now();
        const bool knownHealth = entity->health && entity->maxHealth && *entity->maxHealth > 0.0f;
        std::string section = "@t" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += now - target_.lastHit() < kHitFlash ? 'H' : HudChannel::kHidden;
        section += knownHealth ? 'K' : HudChannel::kHidden;
        section += field('f', entity->name.empty() ? entity->nameTag : entity->name, kNameWidth);
        std::string bar;
        if (knownHealth) {
            const double health = std::max(0.0f, *entity->health);
            section += field('c', number(health) + "/" + number(*entity->maxHealth), kHealthWidth);
            auto filled = static_cast<size_t>(std::lround(health / *entity->maxHealth * kBarSegments));
            filled = std::min(kBarSegments, std::max<size_t>(health > 0.0 ? 1 : 0, filled));
            for (size_t segment = 0; segment < kBarSegments; ++segment) {
                bar += segment < filled ? static_cast<char>('A' + segment) : HudChannel::kHidden;
            }
        } else {
            section += field('c', {}, kHealthWidth);
            bar = std::string(kBarSegments, HudChannel::kHidden);
        }
        section += bar;
        section += field('7', number(distance(context.world().player().position, entity->position)) + "m",
                         kDistanceWidth);
        hud.set(HudSection::Target, section);
    }

private:
    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    HudTarget target_;
};

SOLAR_MODULE(TargetHud);

}
}
