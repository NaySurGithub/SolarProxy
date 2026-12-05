#include "HudTarget.h"
#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace solar {
namespace {
constexpr uint64_t kIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 34);
const std::vector<std::string> kColors{"Red", "Orange", "Yellow", "Green", "Blue", "Purple", "Pink", "White"};
EntityDataEntry metadataInt(int32_t key, int32_t value) {
    EntityDataEntry e;
    e.mId = key; e.mFormat = EntityDataFormat::Int; e.mIntValue = value;
    return e;
}
EntityDataEntry scalar(int32_t key, float value) {
    EntityDataEntry e;
    e.mId = key; e.mFormat = EntityDataFormat::Float; e.mFloatValue = value;
    return e;
}
class TargetCircle final : public Module {
public:
    TargetCircle() : Module({"target_circle", "TargetCircle", ModuleCategory::Visual,
                             "Shows an animated ring around your TargetHUD target, players only"}),
                     color_(choice("color", "Color", kColors, "Red")) {
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &p, PacketEvent &e) {
            if (const auto *entity = clientAttackTarget(e.context(), p)) target_.hit(*entity);
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &e) {
            clear(e.context()); target_.reset(e.context());
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &e) {
            clear(e.context()); target_.reset(e.context());
        });
    }
    void onEnable(ModuleContext &c) override { target_.reset(c); }
    void onDisable(ModuleContext &c) override { clear(c); target_.reset(c); }
    void onSettingsChanged(ModuleContext &c) override { clear(c); }
    void onTick(ModuleContext &c) override {
        const auto *target = target_.current(c);
        if (!target || !target->isPlayer() || target->runtimeId == c.world().player().runtimeId ||
            moduleEnabled(c, "ghost")) { clear(c); return; }
        auto feet = target->feetPosition();
        const NavigationWorld terrain(c.blocks());
        const int x = static_cast<int>(std::floor(feet.x)), z = static_cast<int>(std::floor(feet.z));
        float ground = -std::numeric_limits<float>::infinity();
        for (int y = static_cast<int>(std::floor(feet.y + 0.25f)); y >= static_cast<int>(std::floor(feet.y)) - 3; --y) {
            for (const auto &box : terrain.boxes({x, y, z})) {
                if (feet.x >= box.minX && feet.x <= box.maxX && feet.z >= box.minZ && feet.z <= box.maxZ &&
                    box.maxY <= feet.y + 0.25f && box.maxY > ground) ground = static_cast<float>(box.maxY);
            }
        }
        if (std::isfinite(ground)) feet.y = ground;
        feet.y += 0.03f;
        if (targetId_ != target->runtimeId) clear(c);
        if (actor_ == 0) {
            actor_ = kIdBase | ++serial_;
            targetId_ = target->runtimeId;
            AddActorPacket p;
            p.mUniqueActorId = static_cast<int64_t>(actor_);
            p.mRuntimeActorId = static_cast<int64_t>(actor_);
            p.mIdentifier = "solar:target_circle";
            p.mPosition = feet;
            EntityDataEntry flags;
            flags.mId = kEntityFlagsKey; flags.mFormat = EntityDataFormat::Long;
            flags.mLongValue = (int64_t{1} << 16) | (int64_t{1} << 17);
            auto index = std::find(kColors.begin(), kColors.end(), color_.value()) - kColors.begin();
            if (index >= static_cast<decltype(index)>(kColors.size())) index = 0;
            p.mMetadata.mEntries = {flags, metadataInt(kEntityVariantKey, static_cast<int32_t>(index)),
                                   scalar(kEntityWidthKey, 0), scalar(kEntityHeightKey, 0)};
            c.sendToPlayer(p);
        } else {
            MoveActorAbsolutePacket p;
            p.mRuntimeActorId = static_cast<int64_t>(actor_);
            p.mPosition = feet;
            c.sendToPlayer(p);
        }
    }
private:
    void clear(ModuleContext &c) {
        if (actor_) { RemoveActorPacket p; p.mUniqueActorId = static_cast<int64_t>(actor_); c.sendToPlayer(p); }
        actor_ = targetId_ = 0;
    }
    ChoiceSetting &color_;
    HudTarget target_;
    uint64_t actor_ = 0, targetId_ = 0, serial_ = 0;
};
SOLAR_MODULE(TargetCircle);
}
}
