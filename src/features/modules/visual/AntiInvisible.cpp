#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <cstdint>

namespace solar {
namespace {

constexpr int64_t kInvisibleFlag = int64_t{1} << 5;

bool reveal(EntityDataMap &metadata) {
    bool changed = false;
    for (auto &entry : metadata.mEntries) {
        if (entry.mId == kEntityFlagsKey && entry.mFormat == EntityDataFormat::Long &&
            (entry.mLongValue & kInvisibleFlag) != 0) {
            entry.mLongValue &= ~kInvisibleFlag;
            changed = true;
        }
    }
    return changed;
}

class AntiInvisible final : public Module {
public:
    AntiInvisible()
        : Module({"anti_invisible", "AntiInvisible", ModuleCategory::Visual, "Shows invisible players and mobs."}),
          playersOnly_(toggle("players_only", "Players Only", true)) {
        onServerPacket<AddPlayerPacket>([](AddPlayerPacket &packet, PacketEvent &event) {
            if (reveal(packet.mMetadata)) {
                event.markModified();
            }
        });
        onServerPacket<AddActorPacket>([this](AddActorPacket &packet, PacketEvent &event) {
            if (!playersOnly_.value() && reveal(packet.mMetadata)) {
                event.markModified();
            }
        });
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            if (!applies(event.context(), static_cast<uint64_t>(packet.mRuntimeActorId))) {
                return;
            }
            if (reveal(packet.mMetadata)) {
                event.markModified();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        refresh(context, true);
    }

    void onDisable(ModuleContext &context) override {
        refresh(context, false);
    }

    void onSettingsChanged(ModuleContext &context) override {
        refresh(context, false);
        refresh(context, true);
    }

private:
    bool applies(ModuleContext &context, uint64_t runtimeId) const {
        const auto &world = context.world();
        if (runtimeId == world.player().runtimeId) {
            return false;
        }
        const auto *entity = world.entity(runtimeId);
        return entity != nullptr && (!playersOnly_.value() || entity->isPlayer());
    }

    void refresh(ModuleContext &context, bool revealing) const {
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if ((entity.flags & kInvisibleFlag) == 0) {
                continue;
            }
            if (revealing && !applies(context, runtimeId)) {
                continue;
            }
            EntityDataEntry flags;
            flags.mId = kEntityFlagsKey;
            flags.mFormat = EntityDataFormat::Long;
            flags.mLongValue = revealing ? entity.flags & ~kInvisibleFlag : entity.flags;
            SetActorDataPacket packet;
            packet.mRuntimeActorId = static_cast<int64_t>(runtimeId);
            packet.mMetadata.mEntries.push_back(flags);
            context.sendToPlayer(packet);
        }
    }

    ToggleSetting &playersOnly_;
};

SOLAR_MODULE(AntiInvisible);

}
}
