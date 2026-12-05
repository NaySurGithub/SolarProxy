#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint8_t kHurtEvent = 2;
constexpr auto kHitConfirm = std::chrono::milliseconds(700);
constexpr int32_t kTintTag = 0x50000000;

const std::vector<std::pair<std::string, uint32_t>> kColors{
    {"Solar", 0xFFA024}, {"Purple", 0xB040FF}, {"Blue", 0x3080FF}, {"Cyan", 0x30E0E0}, {"Green", 0x40E060},
    {"Pink", 0xFF50B0},  {"White", 0xFFFFFF},  {"Gold", 0xFFD030}, {"Rainbow", 0},
};
constexpr std::array<uint32_t, 6> kRainbow{0xFF4040, 0xFFA024, 0xFFE030, 0x40E060, 0x3080FF, 0xB040FF};

std::vector<std::string> colorNames() {
    std::vector<std::string> names;
    for (const auto &[name, rgb] : kColors) names.push_back(name);
    return names;
}

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

class HitColor final : public Module {
public:
    HitColor()
        : Module({"hit_color", "HitColor", ModuleCategory::Visual,
                  "Tints the player you hit with a colour, on top of the red hurt flash.", false, {"hitcolor"}}),
          color_(choice("color", "Color", colorNames(), "Solar")),
          duration_(integer("duration", "Duration (ms)", 400, 100, 1500)),
          intensity_(integer("intensity", "Intensity (%)", 50, 10, 100)) {
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *entity = clientAttackTarget(event.context(), packet)) {
                attacked_[entity->runtimeId] = Clock::now();
            }
        });
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId != kHurtEvent) return;
            const auto runtimeId = static_cast<uint64_t>(packet.mRuntimeActorId);
            const auto attacked = attacked_.find(runtimeId);
            if (attacked == attacked_.end() || Clock::now() - attacked->second > kHitConfirm) return;
            attacked_.erase(attacked);
            hit(event.context(), runtimeId);
        });
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            const auto tinted = tinted_.find(static_cast<uint64_t>(packet.mRuntimeActorId));
            if (tinted == tinted_.end()) return;
            for (auto &entry : packet.mMetadata.mEntries) {
                if (entry.mId == kEntityVariantKey) {
                    tinted->second.serverVariant = entry.mIntValue;
                    entry.mIntValue = tinted->second.mark;
                    event.markModified();
                }
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        attackSerial_ = context.automation().attackSerial;
    }

    void onDisable(ModuleContext &context) override {
        for (const auto &[runtimeId, tint] : tinted_) {
            setVariant(context, runtimeId, tint.serverVariant);
        }
        tinted_.clear();
        attacked_.clear();
    }

    void onTick(ModuleContext &context) override {
        for (const auto &attack : attacksSince(context, attackSerial_)) {
            attacked_[attack.target] = Clock::now();
        }
        const auto now = Clock::now();
        for (auto it = tinted_.begin(); it != tinted_.end();) {
            if (now >= it->second.until) {
                setVariant(context, it->first, it->second.serverVariant);
                it = tinted_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = attacked_.begin(); it != attacked_.end();) {
            it = now - it->second > kHitConfirm ? attacked_.erase(it) : std::next(it);
        }
    }

private:
    struct Tint {
        int32_t mark = 0;
        int32_t serverVariant = 0;
        Clock::time_point until;
    };

    uint32_t colour() {
        if (color_.value() == "Rainbow") return kRainbow[rainbow_++ % kRainbow.size()];
        for (const auto &[name, rgb] : kColors) {
            if (name == color_.value()) return rgb;
        }
        return kColors.front().second;
    }

    void hit(ModuleContext &context, uint64_t runtimeId) {
        const auto *entity = context.world().entity(runtimeId);
        if (entity == nullptr || !entity->isPlayer()) return;
        const int level = static_cast<int>(std::lround(intensity_.value() * 15.0 / 100.0));
        const int32_t mark = kTintTag | (level << 24) | static_cast<int32_t>(colour() & 0xFFFFFF);
        auto &tint = tinted_[runtimeId];
        if (tint.mark == 0) tint.serverVariant = 0;
        tint.mark = mark;
        tint.until = Clock::now() + std::chrono::milliseconds(duration_.value());
        setVariant(context, runtimeId, mark);
    }

    static void setVariant(ModuleContext &context, uint64_t runtimeId, int32_t variant) {
        if (context.world().entity(runtimeId) == nullptr) return;
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        data.mMetadata.mEntries = {intEntry(kEntityVariantKey, variant)};
        context.sendToPlayer(data);
    }

    ChoiceSetting &color_;
    IntegerSetting &duration_;
    IntegerSetting &intensity_;
    std::unordered_map<uint64_t, Clock::time_point> attacked_;
    std::unordered_map<uint64_t, Tint> tinted_;
    uint64_t attackSerial_ = 0;
    size_t rainbow_ = 0;
};

SOLAR_MODULE(HitColor);

}
}
