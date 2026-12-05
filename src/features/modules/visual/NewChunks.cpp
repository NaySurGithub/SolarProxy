#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"

#include <chrono>
#include <climits>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
using ChunkKey = std::pair<int, int>;

constexpr size_t kMaximumRecentAlerts = 5;
constexpr std::chrono::seconds kAlertWindow{60};
constexpr std::chrono::seconds kChunkAlertCooldown{45};
constexpr std::chrono::seconds kCleanupInterval{30};
constexpr std::chrono::minutes kForgetAfter{2};
constexpr float kSoundVolume = 1.49f;
constexpr float kSoundPitch = 1.99f;

class NewChunks final : public Module {
public:
    NewChunks()
        : Module({"new_chunks", "NewChunks", ModuleCategory::Visual, "Alerts you about chunks that are likely new.",
                  false, {"nc"}}),
          notificationMode_(choice("notification_mode", "Notification Mode", {"Chat", "Toast", "Both"}, "Both")),
          soundAlerts_(toggle("sound_alerts", "Sound Alerts", false)) {
        setForm(chat::gray() + "New Chunks highlights chunks that are likely freshly generated on Java servers.\n" +
                    chat::gray() + "It watches for flowing liquid updates after chunk loads.",
                true);
        onServerPacket<LevelChunkPacket>([this](LevelChunkPacket &packet, PacketEvent &event) {
            loaded(event.context(), {packet.mChunkX, packet.mChunkZ});
        });
        onServerPacket<SubChunkPacket>([this](SubChunkPacket &packet, PacketEvent &event) {
            for (const auto &entry : packet.mSubChunks) {
                loaded(event.context(), {packet.mCenterPosition.x + entry.mPosition.x,
                                         packet.mCenterPosition.z + entry.mPosition.z});
            }
        });
        onServerPacket<UpdateBlockPacket>([this](UpdateBlockPacket &packet, PacketEvent &event) {
            changed(event.context(), packet.mBlockPosition.x, packet.mBlockPosition.z);
        });
        onServerPacket<UpdateSubChunkBlocksPacket>([this](UpdateSubChunkBlocksPacket &packet, PacketEvent &event) {
            for (const auto &entry : packet.mStandardBlocks) {
                changed(event.context(), entry.mPosition.x, entry.mPosition.z);
            }
            for (const auto &entry : packet.mExtraBlocks) {
                changed(event.context(), entry.mPosition.x, entry.mPosition.z);
            }
        });
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

private:
    void reset() {
        known_.clear();
        notified_.clear();
        alerted_.clear();
        recentAlerts_.clear();
        lastCleanup_ = {};
    }

    void loaded(ModuleContext &context, const ChunkKey &chunk) {
        const int dimension = context.world().player().dimensionId;
        if (dimension_ != dimension) {
            reset();
            dimension_ = dimension;
        }
        known_[chunk] = Clock::now();
        cleanup();
    }

    void changed(ModuleContext &context, int x, int z) {
        const ChunkKey chunk{x >> 4, z >> 4};
        if (known_.count(chunk) == 0 || notified_.count(chunk) != 0) {
            return;
        }
        if (notify(context, chunk)) {
            notified_[chunk] = Clock::now();
        }
    }

    bool notify(ModuleContext &context, const ChunkKey &chunk) {
        const auto now = Clock::now();
        while (!recentAlerts_.empty() && now - recentAlerts_.front() >= kAlertWindow) {
            recentAlerts_.pop_front();
        }
        if (recentAlerts_.size() >= kMaximumRecentAlerts) {
            return false;
        }
        const auto last = alerted_.find(chunk);
        if (last != alerted_.end() && now - last->second < kChunkAlertCooldown) {
            return false;
        }
        const auto blockX = std::to_string(chunk.first * 16);
        const auto blockZ = std::to_string(chunk.second * 16);
        const auto &mode = notificationMode_.value();
        if (mode != "Toast") {
            context.message(chat::code('6') + "New Chunks: " + chat::code('a') +
                            trf(context, "Likely new chunk at {0} - flowing update",
                                {chat::code('6') + "[" + blockX + ", " + blockZ + "]" + chat::code('a')}));
        }
        if (mode != "Chat") {
            TextPacket tip;
            tip.mType = TextPacket::Type::Tip;
            tip.mNeedsTranslation = false;
            tip.mSourceName = "New Chunks";
            tip.mMessage = trf(context, "Likely new chunk {0}", {"[" + blockX + ", " + blockZ + "]"});
            context.sendToPlayer(tip);
        }
        if (soundAlerts_.value()) {
            PlaySoundPacket sound;
            sound.mSound = "random.orb";
            sound.mPosition = context.world().player().position;
            sound.mVolume = kSoundVolume;
            sound.mPitch = kSoundPitch;
            context.sendToPlayer(sound);
        }
        recentAlerts_.push_back(now);
        alerted_[chunk] = now;
        return true;
    }

    void cleanup() {
        const auto now = Clock::now();
        if (lastCleanup_ != Clock::time_point{} && now - lastCleanup_ < kCleanupInterval) {
            return;
        }
        lastCleanup_ = now;
        for (auto entry = known_.begin(); entry != known_.end();) {
            if (now - entry->second <= kForgetAfter) {
                ++entry;
                continue;
            }
            notified_.erase(entry->first);
            alerted_.erase(entry->first);
            entry = known_.erase(entry);
        }
    }

    ChoiceSetting &notificationMode_;
    ToggleSetting &soundAlerts_;
    int dimension_ = INT_MIN;
    std::map<ChunkKey, Clock::time_point> known_;
    std::map<ChunkKey, Clock::time_point> notified_;
    std::map<ChunkKey, Clock::time_point> alerted_;
    std::deque<Clock::time_point> recentAlerts_;
    Clock::time_point lastCleanup_{};
};

SOLAR_MODULE(NewChunks);

}
}
