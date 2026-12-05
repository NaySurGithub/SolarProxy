#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/KillEffects.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <cmath>

#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint8_t kDeathEvent = 3;
constexpr uint8_t kInstantDeathEvent = 61;
constexpr auto kKillWindow = std::chrono::seconds(3);
constexpr double kRestoreDelay = 1.0;
constexpr uint64_t kEffectIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 46);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;

const std::string kMyKills = "My Kills";
const std::string kAllDeaths = "All Deaths";

std::vector<std::string> effectNames() {
    std::vector<std::string> names;
    for (const auto &effect : killEffects()) names.push_back(effect.name);
    return names;
}

EntityDataEntry dataEntry(int32_t id, EntityDataFormat format) {
    EntityDataEntry data;
    data.mId = id;
    data.mFormat = format;
    return data;
}

class KillEffect final : public Module {
public:
    KillEffect()
        : Module({"kill_effect", "KillEffect", ModuleCategory::Visual,
                  "Plays an effect where a player you hit dies, or on every death.", false,
                  {"killfx", "deathlightning"}}),
          style_(choice("style", "Style", effectNames(), effectNames().front())),
          trigger_(choice("trigger", "Trigger", {kMyKills, kAllDeaths}, kMyKills)),
          sound_(toggle("sound", "Sound", true)),
          mobs_(toggle("mobs", "Mobs Too", false)) {
        mobs_.setHint("Also for mobs, not only players");
        trigger_.setHint("Your kills only, or every death you see (yours included)");
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *entity = clientAttackTarget(event.context(), packet)) {
                hits_[entity->runtimeId] = Clock::now();
            }
        });
        onServerPacket<ActorEventPacket>([this](ActorEventPacket &packet, PacketEvent &event) {
            if (packet.mEventId != kDeathEvent && packet.mEventId != kInstantDeathEvent) return;
            killed(event.context(), static_cast<uint64_t>(packet.mRuntimeActorId));
        });
    }

    void onDisable(ModuleContext &context) override {
        for (const auto &effect : effects_) {
            remove(context, effect.runtimeId);
        }
        effects_.clear();
        for (const auto &body : consumed_) setScale(context, body.runtimeId, 1.0f);
        consumed_.clear();
        hits_.clear();
    }

    void onTick(ModuleContext &context) override {
        const auto now = Clock::now();
        for (auto it = effects_.begin(); it != effects_.end();) {
            if (now >= it->removeAt) {
                remove(context, it->runtimeId);
                it = effects_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = consumed_.begin(); it != consumed_.end();) {
            const double progress = std::chrono::duration<double>(now - it->start) / it->duration;
            if (progress >= 1.0 + kRestoreDelay) {
                setScale(context, it->runtimeId, 1.0f);
                it = consumed_.erase(it);
                continue;
            }
            setScale(context, it->runtimeId, static_cast<float>(std::max(0.0, 1.0 - progress)));
            ++it;
        }
        for (auto it = hits_.begin(); it != hits_.end();) {
            it = now - it->second > kKillWindow ? hits_.erase(it) : std::next(it);
        }
    }

private:
    struct Effect {
        uint64_t runtimeId;
        Clock::time_point removeAt;
    };

    struct Consumed {
        uint64_t runtimeId;
        Clock::time_point start;
        std::chrono::milliseconds duration;
    };

    static void setScale(ModuleContext &context, uint64_t runtimeId, float scale) {
        if (context.world().entity(runtimeId) == nullptr) return;
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        auto entry = dataEntry(kEntityScaleKey, EntityDataFormat::Float);
        entry.mFloatValue = scale;
        data.mMetadata.mEntries = {entry};
        context.sendToPlayer(data);
    }

    void killed(ModuleContext &context, uint64_t runtimeId) {
        const auto hit = hits_.find(runtimeId);
        const bool mine = hit != hits_.end() && Clock::now() - hit->second <= kKillWindow;
        if (hit != hits_.end()) hits_.erase(hit);
        Vector3f at;
        const auto &self = context.world().player();
        if (runtimeId == self.runtimeId) {
            if (trigger_.value() != kAllDeaths) return;
            at = self.feetPosition();
        } else {
            if (!mine && trigger_.value() != kAllDeaths) return;
            const auto *entity = context.world().entity(runtimeId);
            if (entity == nullptr || (!entity->isPlayer() && !mobs_.value())) return;
            at = entity->feetPosition();
        }
        for (const auto &effect : killEffects()) {
            if (effect.name != style_.value()) continue;
            for (const auto &spawned : effect.spawns) spawn(context, spawned.identifier, at, spawned.lifetime);
            if (effect.consumeVictim.count() > 0 && runtimeId != self.runtimeId) {
                consumed_.push_back({runtimeId, Clock::now(), effect.consumeVictim});
            }
            if (sound_.value()) {
                for (const auto &sound : effect.sounds) play(context, sound.name, at, sound.volume, sound.pitch);
            }
        }
    }

    void spawn(ModuleContext &context, const std::string &identifier, const Vector3f &at,
               std::chrono::milliseconds lifetime) {
        const uint64_t runtimeId = kEffectIdBase | ++serial_;
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(runtimeId);
        actor.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        actor.mIdentifier = identifier;
        actor.mPosition = at;
        const auto &eye = context.world().player().position;
        const float yaw = static_cast<float>(std::atan2(-(eye.x - at.x), eye.z - at.z) * 180.0 / 3.14159265358979);
        actor.mRotation = {0.0f, yaw};
        actor.mHeadRotation = yaw;
        actor.mBodyRotation = yaw;
        auto flags = dataEntry(kEntityFlagsKey, EntityDataFormat::Long);
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        auto width = dataEntry(kEntityWidthKey, EntityDataFormat::Float);
        width.mFloatValue = 0.0f;
        auto height = dataEntry(kEntityHeightKey, EntityDataFormat::Float);
        height.mFloatValue = 0.0f;
        actor.mMetadata.mEntries = identifier.rfind("solar:", 0) == 0 ? std::vector<EntityDataEntry>{flags, width, height}
                                                                      : std::vector<EntityDataEntry>{width, height};
        context.sendToPlayer(actor);
        effects_.push_back({runtimeId, Clock::now() + lifetime});
    }

    static void remove(ModuleContext &context, uint64_t runtimeId) {
        RemoveActorPacket remove;
        remove.mUniqueActorId = static_cast<int64_t>(runtimeId);
        context.sendToPlayer(remove);
    }

    static void play(ModuleContext &context, const std::string &name, const Vector3f &at, float volume, float pitch) {
        PlaySoundPacket sound;
        sound.mSound = name;
        sound.mPosition = at;
        sound.mVolume = volume;
        sound.mPitch = pitch;
        context.sendToPlayer(sound);
    }

    ChoiceSetting &style_;
    ChoiceSetting &trigger_;
    ToggleSetting &sound_;
    ToggleSetting &mobs_;
    std::unordered_map<uint64_t, Clock::time_point> hits_;
    std::vector<Effect> effects_;
    std::vector<Consumed> consumed_;
    uint64_t serial_ = 0;
};

SOLAR_MODULE(KillEffect);

}
}
