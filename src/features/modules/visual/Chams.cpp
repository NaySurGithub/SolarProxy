#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

constexpr int kMarkBase = 30000;

const std::string kSkin = "Skin";
const std::string kColor = "Color";
constexpr int kPaintFlag = 256;

const std::vector<std::string> kColors{"Red", "Solar", "Purple", "Blue", "Cyan", "Green", "Pink", "White", "Gold"};

EntityDataEntry skinIdEntry(int32_t value) {
    EntityDataEntry entry;
    entry.mId = kEntitySkinIdKey;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

int paletteIndex(const std::string &name) {
    for (size_t index = 0; index < kColors.size(); ++index) {
        if (kColors[index] == name) return static_cast<int>(index);
    }
    return 0;
}

constexpr int kHandBase = 32000;
const std::string kOff = "Off";

std::vector<std::string> handColors() {
    std::vector<std::string> names{kOff};
    names.insert(names.end(), kColors.begin(), kColors.end());
    return names;
}

class Chams final : public Module {
public:
    Chams()
        : Module({"chams", "Chams", ModuleCategory::Visual, "Shows the whole body of players through walls.", false,
                  {"chams"}}),
          style_(choice("style", "Style", {kSkin, kColor}, kSkin)),
          color_(choice("color", "Color", kColors, "Red")),
          friendColor_(choice("friend_color", "Friend Color", kColors, "Green")),
          opacity_(integer("opacity", "Opacity (%)", 100, 10, 100)),
          friends_(toggle("friends", "Friends Too", true)),
          handColor_(choice("hand_color", "Hand Color", handColors(), kOff)),
          handOpacity_(integer("hand_opacity", "Hand Opacity (%)", 60, 10, 100)) {
        setArrayInfo({"style"});
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            if (hand_ == 0 || static_cast<uint64_t>(packet.mRuntimeActorId) != event.context().world().player().runtimeId) {
                return;
            }
            for (auto &entry : packet.mMetadata.mEntries) {
                if (entry.mId != kEntityVariantKey) continue;
                serverVariant_ = entry.mIntValue;
                entry.mIntValue = hand_;
                event.markModified();
            }
        });
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            const auto marked = marked_.find(static_cast<uint64_t>(packet.mRuntimeActorId));
            if (marked == marked_.end()) return;
            for (auto &entry : packet.mMetadata.mEntries) {
                if (entry.mId != kEntitySkinIdKey) continue;
                marked->second.serverSkinId = entry.mIntValue;
                entry.mIntValue = marked->second.mark;
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        if (hand_ != 0) sendVariant(context, serverVariant_);
        hand_ = 0;
        handOwner_ = 0;
        for (const auto &[runtimeId, mark] : marked_) {
            send(context, runtimeId, mark.serverSkinId);
        }
        marked_.clear();
    }

    void onTick(ModuleContext &context) override {
        tintHand(context);
        const auto &world = context.world();
        const auto &self = world.player();
        const int opacity = std::max(1, static_cast<int>(std::lround(opacity_.value() * 15.0 / 100.0)));
        const int paint = style_.value() == kColor ? kPaintFlag : 0;
        std::unordered_map<uint64_t, Mark> next;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == self.runtimeId || !entity.isPlayer() || isDead(entity) ||
                isNonCombatant(entity.identifier)) {
                continue;
            }
            const bool isFriend = context.friends().contains(entity);
            if (isFriend && !friends_.value()) continue;
            if (inSight(context, toCombatVec(self.position), entity)) continue;
            const int value = kMarkBase + paint + opacity * 16 +
                              paletteIndex(isFriend ? friendColor_.value() : color_.value());
            Mark mark;
            if (const auto found = marked_.find(runtimeId); found != marked_.end()) {
                mark = found->second;
                marked_.erase(found);
            }
            if (mark.mark != value) {
                mark.mark = value;
                send(context, runtimeId, value);
            }
            next[runtimeId] = mark;
        }
        for (const auto &[runtimeId, mark] : marked_) {
            send(context, runtimeId, mark.serverSkinId);
        }
        marked_ = std::move(next);
    }

private:
    static bool inSight(ModuleContext &context, const CombatVec &eye, const Entity &entity) {
        const auto feet = toCombatVec(entity.feetPosition());
        const double height = std::max(static_cast<double>(entity.height), static_cast<double>(kDefaultEntityHeight));
        for (const double fraction : {0.9, 0.55, 0.1}) {
            const CombatVec target{feet.x, feet.y + height * fraction, feet.z};
            const CombatVec offset{target.x - eye.x, target.y - eye.y, target.z - eye.z};
            const double distance = std::sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
            if (distance < 1e-6) return true;
            const CombatVec direction{offset.x / distance, offset.y / distance, offset.z / distance};
            if (!reachPathBlocked(context, eye, direction, distance)) return true;
        }
        return false;
    }

    struct Mark {
        int mark = 0;
        int serverSkinId = 0;
    };

    static void send(ModuleContext &context, uint64_t runtimeId, int skinId) {
        if (context.world().entity(runtimeId) == nullptr) return;
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        data.mMetadata.mEntries = {skinIdEntry(skinId)};
        context.sendToPlayer(data);
    }

    void tintHand(ModuleContext &context) {
        const auto runtimeId = context.world().player().runtimeId;
        if (runtimeId == 0) return;
        if (runtimeId != handOwner_) {
            handOwner_ = runtimeId;
            hand_ = 0;
        }
        int wanted = 0;
        if (handColor_.value() != kOff) {
            const int opacity = std::max(1, static_cast<int>(std::lround(handOpacity_.value() * 15.0 / 100.0)));
            wanted = kHandBase + paletteIndex(handColor_.value()) + opacity * 16;
        }
        if (wanted == hand_) return;
        sendVariant(context, wanted == 0 ? serverVariant_ : wanted);
        hand_ = wanted;
    }

    static void sendVariant(ModuleContext &context, int32_t value) {
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(context.world().player().runtimeId);
        EntityDataEntry entry;
        entry.mId = kEntityVariantKey;
        entry.mFormat = EntityDataFormat::Int;
        entry.mIntValue = value;
        data.mMetadata.mEntries = {entry};
        context.sendToPlayer(data);
    }

    ChoiceSetting &style_;
    ChoiceSetting &color_;
    ChoiceSetting &friendColor_;
    IntegerSetting &opacity_;
    ToggleSetting &friends_;
    ChoiceSetting &handColor_;
    IntegerSetting &handOpacity_;
    int32_t hand_ = 0;
    int32_t serverVariant_ = 0;
    uint64_t handOwner_ = 0;
    std::unordered_map<uint64_t, Mark> marked_;
};

SOLAR_MODULE(Chams);

}
}
