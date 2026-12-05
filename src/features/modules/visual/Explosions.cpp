#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

const std::string kIdentifier = "solar:explosion_radius";
const std::set<std::string> kExplosives = {"minecraft:tnt", "minecraft:tnt_minecart"};
constexpr uint64_t kIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 41);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
constexpr double kPi = 3.14159265358979;
constexpr size_t kMaximumTnt = 5;
constexpr int kSearchUp = 4;
constexpr int kSearchDown = 8;
constexpr float kLift = 0.02f;

struct Ring {
    double radius;
    int segments;
    bool red;
};
constexpr Ring kRings[] = {{4.0, 32, false}, {8.0, 48, true}};

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

EntityDataEntry floatEntry(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

class Explosions final : public Module {
public:
    Explosions()
        : Module({"explosions", "Explosions", ModuleCategory::Visual, "Shows the explosion radius of TNT.", false,
                  {"tntradius"}}),
          blink_(toggle("blink", "Blink", true)) {
        blink_.setHint("Makes the rings blink while the TNT is about to explode");
    }

    void onDisable(ModuleContext &context) override {
        for (auto &[tnt, rings] : tnts_) clear(context, rings);
        tnts_.clear();
    }

    void onSettingsChanged(ModuleContext &context) override {
        for (auto &[tnt, rings] : tnts_) {
            for (const auto &segment : rings.segments) {
                SetActorDataPacket data;
                data.mRuntimeActorId = static_cast<int64_t>(segment.id);
                data.mMetadata.mEntries = {intEntry(kEntityVariantKey, variant(segment.red))};
                context.sendToPlayer(data);
            }
        }
    }

    void onTick(ModuleContext &context) override {
        const auto &world = context.world();
        const auto &eye = world.player().position;
        std::vector<std::pair<double, uint64_t>> wanted;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (kExplosives.count(entity.identifier) == 0) continue;
            const double dx = entity.position.x - eye.x, dy = entity.position.y - eye.y, dz = entity.position.z - eye.z;
            wanted.emplace_back(dx * dx + dy * dy + dz * dz, runtimeId);
        }
        std::sort(wanted.begin(), wanted.end());
        if (wanted.size() > kMaximumTnt) wanted.resize(kMaximumTnt);
        for (auto it = tnts_.begin(); it != tnts_.end();) {
            const bool kept = std::any_of(wanted.begin(), wanted.end(), [&](const auto &w) { return w.second == it->first; });
            if (!kept) {
                clear(context, it->second);
                it = tnts_.erase(it);
            } else {
                ++it;
            }
        }
        const uint64_t revision = context.blocks().revision();
        for (const auto &[distance, runtimeId] : wanted) {
            const auto &at = world.entity(runtimeId)->position;
            auto &rings = tnts_[runtimeId];
            if (!rings.segments.empty() && rings.revision == revision && at.x == rings.at.x && at.y == rings.at.y &&
                at.z == rings.at.z) {
                continue;
            }
            rings.at = at;
            rings.revision = revision;
            place(context, rings);
        }
    }

private:
    struct Segment {
        uint64_t id = 0;
        bool red = false;
        Vector3f at;
        float yaw = 0.0f;
    };

    struct Rings {
        Vector3f at;
        uint64_t revision = 0;
        std::vector<Segment> segments;
    };

    int32_t variant(bool red) const { return (blink_.value() ? 1 : 0) | (red ? 2 : 0); }

    static float groundY(ModuleContext &context, double x, double y, double z) {
        const auto &blocks = context.blocks();
        const int bx = static_cast<int>(std::floor(x)), bz = static_cast<int>(std::floor(z));
        const int top = static_cast<int>(std::floor(y)) + kSearchUp;
        auto solid = [&](int by) {
            const auto lookup = blocks.blockAt(bx, by, bz);
            if (!lookup.found() || lookup.state == nullptr) return false;
            const std::optional<std::string> name = lookup.state->name;
            return !passableBlock(name) && !liquidBlock(*name);
        };
        for (int by = top; by >= top - kSearchUp - kSearchDown; --by) {
            if (solid(by) && !solid(by + 1)) return static_cast<float>(by + 1);
        }
        return static_cast<float>(y);
    }

    void place(ModuleContext &context, Rings &rings) {
        size_t index = 0;
        for (const auto &ring : kRings) {
            for (int i = 0; i < ring.segments; ++i, ++index) {
                const double angle = (i + 0.5) * 2.0 * kPi / ring.segments;
                const double dx = std::cos(angle), dz = std::sin(angle);
                const double x = rings.at.x + dx * ring.radius, z = rings.at.z + dz * ring.radius;
                const Vector3f spot{static_cast<float>(x), groundY(context, x, rings.at.y, z) + kLift, static_cast<float>(z)};
                const auto yaw = static_cast<float>(std::atan2(-dx, dz) * 180.0 / kPi);
                if (index >= rings.segments.size()) {
                    Segment segment{kIdBase | ++serial_, ring.red, spot, yaw};
                    spawn(context, segment);
                    rings.segments.push_back(segment);
                    continue;
                }
                auto &segment = rings.segments[index];
                if (segment.at.x == spot.x && segment.at.y == spot.y && segment.at.z == spot.z) continue;
                segment.at = spot;
                MoveActorAbsolutePacket move;
                move.mRuntimeActorId = static_cast<int64_t>(segment.id);
                move.mPosition = spot;
                move.mRotation = {0.0f, yaw, yaw};
                context.sendToPlayer(move);
            }
        }
    }

    void spawn(ModuleContext &context, const Segment &segment) const {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(segment.id);
        actor.mRuntimeActorId = static_cast<int64_t>(segment.id);
        actor.mIdentifier = kIdentifier;
        actor.mPosition = segment.at;
        actor.mRotation = {0.0f, segment.yaw};
        actor.mHeadRotation = segment.yaw;
        actor.mBodyRotation = segment.yaw;
        EntityDataEntry flags;
        flags.mId = kEntityFlagsKey;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        actor.mMetadata.mEntries = {flags, intEntry(kEntityVariantKey, variant(segment.red)),
                                    floatEntry(kEntityWidthKey, 0.0f), floatEntry(kEntityHeightKey, 0.0f)};
        context.sendToPlayer(actor);
    }

    static void clear(ModuleContext &context, Rings &rings) {
        for (const auto &segment : rings.segments) {
            RemoveActorPacket packet;
            packet.mUniqueActorId = static_cast<int64_t>(segment.id);
            context.sendToPlayer(packet);
        }
        rings.segments.clear();
    }

    ToggleSetting &blink_;
    std::unordered_map<uint64_t, Rings> tnts_;
    uint64_t serial_ = 0;
};

SOLAR_MODULE(Explosions);

}
}
