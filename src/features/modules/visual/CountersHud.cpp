#include "solar/core/ChatStyle.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"

#include <chrono>
#include <cstdio>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kFieldWidth = 20;
constexpr uint8_t kHurtEvent = 2;
constexpr auto kHitConfirm = std::chrono::milliseconds(700);
constexpr auto kComboExpiry = std::chrono::seconds(3);
constexpr auto kReachExpiry = std::chrono::seconds(10);

std::string line(bool shown, const std::string &name, const std::string &value) {
    return HudChannel::text(shown ? chat::code('7') + name + " " + chat::code('f') + value : std::string(),
                            kFieldWidth);
}

class CountersHud final : public Module {
public:
    CountersHud()
        : Module({"counters_hud", "Counters", ModuleCategory::Visual,
                  "Shows your ping, combo and reach on the HUD", false, {"counters"}}),
          positionX_(integer("pos_x", "Position X", 0, 0, HudChannel::kGridColumns - 1)),
          positionY_(integer("pos_y", "Position Y", 2, 0, HudChannel::kGridRows - 1)),
          ping_(toggle("ping", "Ping", true)), combo_(toggle("combo", "Combo", true)),
          reach_(toggle("reach", "Reach", true)) {
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *entity = clientAttackTarget(event.context(), packet)) {
                attacked(event.context(), *entity);
            }
        });
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId != kHurtEvent) {
                return;
            }
            const auto now = Clock::now();
            if (packet.mRuntimeActorId == event.context().world().player().runtimeId) {
                hits_ = 0;
            } else if (packet.mRuntimeActorId == pending_ && now - attackedAt_ < kHitConfirm) {
                if (pending_ != comboTarget_ || now - lastHit_ > kComboExpiry) {
                    hits_ = 0;
                }
                ++hits_;
                comboTarget_ = pending_;
                lastHit_ = now;
                pending_ = 0;
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        hits_ = 0;
        pending_ = 0;
        lastReach_.reset();
        attackSerial_ = context.automation().attackSerial;
    }

    void onDisable(ModuleContext &context) override {
        context.automation().hud.hide(HudSection::Counters);
    }

    void onTick(ModuleContext &context) override {
        auto &automation = context.automation();
        if (automation.attackSerial != attackSerial_) {
            attackSerial_ = automation.attackSerial;
            if (!automation.attacks.empty()) {
                if (const auto *entity = context.world().entity(automation.attacks.back().target)) {
                    attacked(context, *entity);
                }
            }
        }
        const auto now = Clock::now();
        if (now - lastHit_ > kComboExpiry) {
            hits_ = 0;
        }
        const int ping = context.pingMs();
        std::string reach = "-";
        if (lastReach_ && now - reachAt_ < kReachExpiry) {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "%.2f", *lastReach_);
            reach = buffer;
        }
        std::string section = "@n" + HudChannel::cell(positionX_.value(), positionY_.value());
        section += line(ping_.value(), "Ping", ping > 0 ? std::to_string(ping) + " ms" : "-");
        section += line(combo_.value(), "Combo", std::to_string(hits_));
        section += line(reach_.value(), "Reach", reach);
        automation.hud.set(HudSection::Counters, section);
    }

private:
    void attacked(ModuleContext &context, const Entity &entity) {
        pending_ = entity.runtimeId;
        attackedAt_ = Clock::now();
        lastReach_ = distance(context.world().player().position, entity.position);
        reachAt_ = attackedAt_;
    }

    IntegerSetting &positionX_;
    IntegerSetting &positionY_;
    ToggleSetting &ping_;
    ToggleSetting &combo_;
    ToggleSetting &reach_;
    uint64_t attackSerial_ = 0;
    uint64_t pending_ = 0;
    uint64_t comboTarget_ = 0;
    Clock::time_point attackedAt_{};
    Clock::time_point lastHit_{};
    int hits_ = 0;
    std::optional<double> lastReach_;
    Clock::time_point reachAt_{};
};

SOLAR_MODULE(CountersHud);

}
}
