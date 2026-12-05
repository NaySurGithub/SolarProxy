#include "solar/game/render/Shape.h"
#include "solar/game/render/ShapeCanvas.h"
#include "solar/game/world/Ballistics.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kTick{50};
constexpr int kMaxTicks = 300;
constexpr int kSubSteps = 4;
constexpr size_t kMaxSegments = 24;
const std::string kSegmentIdentifier = "solar:trajectory_segment";
constexpr uint64_t kSegmentIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 36);
constexpr double kDegrees = 180.0 / 3.14159265358979;
constexpr double kHandSide = 0.16;
constexpr double kHandDrop = 0.1;
constexpr double kScalePerBlock = 1.0 / 10.0;
constexpr double kMinScale = 0.08;
constexpr double kMaxScale = 3.0;
constexpr size_t kColorLength = 32;
constexpr double kArrowGravity = 0.05;
constexpr double kThrownGravity = 0.03;
constexpr double kDrag = 0.99;
const std::string kMarkerIdentifier = "solar:trajectory_marker";
constexpr uint64_t kMarkerId = (uint64_t{1} << 47) | (uint64_t{1} << 37);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
constexpr double kFaceLift = 0.52;
constexpr std::array<std::array<int, 3>, 6> kNormals{{{0, 1, 0}, {0, -1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}}};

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

struct Item {
    const char *identifier;
    bool drawn;
    ProjectilePhysics physics;
};

const std::array<Item, 10> kItems{{
    {"minecraft:bow", true, {0.0, kArrowGravity, kDrag}},
    {"minecraft:crossbow", false, {3.15, kArrowGravity, kDrag}},
    {"minecraft:trident", false, {2.5, kArrowGravity, kDrag}},
    {"minecraft:snowball", false, {1.5, kThrownGravity, kDrag}},
    {"minecraft:egg", false, {1.5, kThrownGravity, kDrag}},
    {"minecraft:wind_charge", false, {1.5, 0.0, 1.0}},
    {"minecraft:splash_potion", false, {0.5, 0.05, kDrag}},
    {"minecraft:lingering_potion", false, {0.5, 0.05, kDrag}},
    {"minecraft:experience_bottle", false, {0.7, 0.07, kDrag}},
    {"minecraft:ender_pearl", false, {1.5, kThrownGravity, kDrag}},
}};

const Item *projectileItem(const std::string &identifier) {
    for (const auto &item : kItems) {
        if (identifier == item.identifier) return &item;
    }
    return nullptr;
}

Vector3f toVector(const CombatVec &value) {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
}

class Trajectories final : public Module {
public:
    Trajectories()
        : Module({"trajectories", "Trajectories", ModuleCategory::Visual,
                  "Shows where the projectile in your hand will fly and what it will hit.", false, {"traj"}}),
          lineColor_(text("line_color", "Line Color (#RRGGBB)", "#FFFFFF", kColorLength)),
          outlineColor_(text("outline_color", "Outline Color (#RRGGBB)", "#FF3333", kColorLength)) {
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemRelease) {
                drawing_ = false;
                return;
            }
            const auto *item = projectileItem(itemIdentifier(event.context().inventory().heldItem()));
            if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir) && item != nullptr && item->drawn) {
                drawing_ = true;
                startedAt_ = Clock::now();
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        drawing_ = false;
        hideMarker(context);
        showTrail(context, {}, 0, {});
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto *item = projectileItem(itemIdentifier(context.inventory().heldItem()));
        if (item == nullptr) {
            drawing_ = false;
            hideMarker(context);
            showTrail(context, {}, 0, {});
            return;
        }
        ProjectilePhysics physics = item->physics;
        if (item->drawn) {
            const int ticks = drawing_ ? static_cast<int>((Clock::now() - startedAt_) / kTick) : kFullBowDraw;
            physics.speed = arrowSpeed(std::max(ticks, 1));
            if (physics.speed <= 0.0) return;
        }
        const uint32_t lineColor = parseColor(lineColor_.value(), argb(255, 255, 255));
        const uint32_t outlineColor = parseColor(outlineColor_.value(), argb(255, 51, 51));

        const auto &player = context.world().player();
        const CombatVec eye = toCombatVec(player.position);
        const double yaw = player.yaw / kDegrees;
        CombatVec position{eye.x - std::cos(yaw) * kHandSide, eye.y - kHandDrop, eye.z - std::sin(yaw) * kHandSide};
        const CombatVec look = lookDirection(player.yaw, player.pitch);
        CombatVec velocity{look.x * physics.speed, look.y * physics.speed, look.z * physics.speed};
        std::vector<CombatVec> path;
        std::optional<Marker> marker;
        for (int tick = 1; tick <= kMaxTicks; ++tick) {
            bool landed = false;
            for (int step = 0; step < kSubSteps; ++step) {
                const CombatVec next{position.x + velocity.x / kSubSteps, position.y + velocity.y / kSubSteps,
                                     position.z + velocity.z / kSubSteps};
                if (const auto *entity = entityAt(context, next)) {
                    landed = true;
                    const auto box = combatBox(context, *entity);
                    const auto feet = entity->feetPosition();
                    auto &outline = canvas.box("traj:land", {},
                                               {static_cast<float>(box.x), static_cast<float>(box.y),
                                                static_cast<float>(box.z)},
                                               outlineColor);
                    outline.position = {feet.x, feet.y + static_cast<float>(box.y) / 2.0f, feet.z};
                    break;
                }
                if (solidAt(context, next)) {
                    landed = true;
                    marker = hitFace(context, position, next, velocity, outlineColor);
                    break;
                }
                position = next;
            }
            path.push_back(position);
            if (landed || position.y < -128.0) break;
            velocity = {velocity.x * physics.drag, velocity.y * physics.drag - physics.gravity,
                        velocity.z * physics.drag};
        }
        showTrail(context, path, lineColor, eye);
        if (marker) {
            showMarker(context, *marker);
        } else {
            hideMarker(context);
        }
    }

private:
    struct Marker {
        Vector3f at;
        int32_t face = 0;
        int32_t rgb = 0;
    };

    static Marker hitFace(ModuleContext &context, const CombatVec &outside, const CombatVec &inside,
                          const CombatVec &velocity, uint32_t color) {
        const std::array<double, 3> from{outside.x, outside.y, outside.z};
        const std::array<double, 3> to{inside.x, inside.y, inside.z};
        const std::array<double, 3> motion{velocity.x, velocity.y, velocity.z};
        const std::array<int, 3> block{static_cast<int>(std::floor(to[0])), static_cast<int>(std::floor(to[1])),
                                       static_cast<int>(std::floor(to[2]))};
        std::array<std::pair<double, int>, 6> faces{};
        for (int face = 0; face < 6; ++face) {
            const auto &normal = kNormals[static_cast<size_t>(face)];
            const int axis = normal[0] != 0 ? 0 : (normal[1] != 0 ? 1 : 2);
            double score = -motion[axis] * normal[axis];
            const bool crossed = std::floor(from[axis]) != std::floor(to[axis]);
            const bool facing = (from[axis] - to[axis]) * normal[axis] > 0.0;
            if (crossed && facing) {
                const double boundary = to[axis] > from[axis] ? std::floor(to[axis]) : std::floor(to[axis]) + 1.0;
                score = 10.0 + (boundary - from[axis]) / (to[axis] - from[axis]);
            }
            faces[static_cast<size_t>(face)] = {score, face};
        }
        std::sort(faces.begin(), faces.end(), [](const auto &l, const auto &r) { return l.first > r.first; });
        int face = faces[0].second;
        for (const auto &[score, candidate] : faces) {
            const auto &normal = kNormals[static_cast<size_t>(candidate)];
            const CombatVec neighbor{block[0] + 0.5 + normal[0], block[1] + 0.5 + normal[1], block[2] + 0.5 + normal[2]};
            if (!solidAt(context, neighbor)) {
                face = candidate;
                break;
            }
        }
        const auto &normal = kNormals[static_cast<size_t>(face)];
        Marker marker;
        marker.at = {static_cast<float>(std::floor(to[0]) + 0.5 + normal[0] * kFaceLift),
                     static_cast<float>(std::floor(to[1]) + 0.5 + normal[1] * kFaceLift),
                     static_cast<float>(std::floor(to[2]) + 0.5 + normal[2] * kFaceLift)};
        marker.face = face;
        marker.rgb = static_cast<int32_t>(color & 0xFFFFFF);
        return marker;
    }

    void showMarker(ModuleContext &context, const Marker &marker) {
        if (!shown_) {
            AddActorPacket actor;
            actor.mUniqueActorId = static_cast<int64_t>(kMarkerId);
            actor.mRuntimeActorId = static_cast<int64_t>(kMarkerId);
            actor.mIdentifier = kMarkerIdentifier;
            actor.mPosition = marker.at;
            EntityDataEntry flags;
            flags.mId = kEntityFlagsKey;
            flags.mFormat = EntityDataFormat::Long;
            flags.mLongValue = kNoAiFlag | kSilentFlag;
            actor.mMetadata.mEntries = {flags, intEntry(kEntityVariantKey, marker.face),
                                        intEntry(kEntityMarkVariantKey, marker.rgb), floatEntry(kEntityWidthKey, 0.0f),
                                        floatEntry(kEntityHeightKey, 0.0f)};
            context.sendToPlayer(actor);
            shown_ = marker;
            return;
        }
        if (shown_->face != marker.face || shown_->rgb != marker.rgb) {
            SetActorDataPacket data;
            data.mRuntimeActorId = static_cast<int64_t>(kMarkerId);
            data.mMetadata.mEntries = {intEntry(kEntityVariantKey, marker.face), intEntry(kEntityMarkVariantKey, marker.rgb)};
            context.sendToPlayer(data);
        }
        if (shown_->at.x != marker.at.x || shown_->at.y != marker.at.y || shown_->at.z != marker.at.z) {
            MoveActorAbsolutePacket move;
            move.mRuntimeActorId = static_cast<int64_t>(kMarkerId);
            move.mPosition = marker.at;
            move.mTeleported = true;
            context.sendToPlayer(move);
        }
        shown_ = marker;
    }

    struct Segment {
        Vector3f at;
        float yaw = 0.0f;
        float pitch = 0.0f;
        int32_t length = 0;
        int32_t rgb = 0;
        float scale = 1.0f;
    };

    void showTrail(ModuleContext &context, const std::vector<CombatVec> &path, uint32_t color, const CombatVec &eye) {
        std::vector<Segment> wanted;
        if (path.size() >= 2) {
            const size_t step = std::max<size_t>(1, (path.size() - 1 + kMaxSegments - 1) / kMaxSegments);
            for (size_t i = 0; i + 1 < path.size(); i += step) {
                const auto &a = path[i];
                const auto &b = path[std::min(i + step, path.size() - 1)];
                const double dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
                const double length = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (length < 1e-3) continue;
                Segment segment;
                segment.at = toVector({(a.x + b.x) / 2.0, (a.y + b.y) / 2.0, (a.z + b.z) / 2.0});
                segment.yaw = static_cast<float>(std::atan2(-dx, dz) * kDegrees);
                segment.pitch = static_cast<float>(-std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * kDegrees);
                const double ex = (a.x + b.x) / 2.0 - eye.x, ey = (a.y + b.y) / 2.0 - eye.y, ez = (a.z + b.z) / 2.0 - eye.z;
                const double scale = std::clamp(std::sqrt(ex * ex + ey * ey + ez * ez) * kScalePerBlock, kMinScale, kMaxScale);
                segment.scale = static_cast<float>(std::round(scale * 50.0) / 50.0);
                segment.length = static_cast<int32_t>(std::lround(length / segment.scale * 1000.0));
                segment.rgb = static_cast<int32_t>(color & 0xFFFFFF);
                wanted.push_back(segment);
            }
        }
        for (size_t i = 0; i < wanted.size(); ++i) {
            const auto &segment = wanted[i];
            const auto id = static_cast<int64_t>(kSegmentIdBase | i);
            if (i >= trail_.size()) {
                AddActorPacket actor;
                actor.mUniqueActorId = id;
                actor.mRuntimeActorId = id;
                actor.mIdentifier = kSegmentIdentifier;
                actor.mPosition = segment.at;
                actor.mRotation = {segment.pitch, segment.yaw};
                actor.mHeadRotation = segment.yaw;
                actor.mBodyRotation = segment.yaw;
                EntityDataEntry flags;
                flags.mId = kEntityFlagsKey;
                flags.mFormat = EntityDataFormat::Long;
                flags.mLongValue = kNoAiFlag | kSilentFlag;
                actor.mMetadata.mEntries = {flags, intEntry(kEntityVariantKey, segment.rgb),
                                            intEntry(kEntityMarkVariantKey, segment.length),
                                            floatEntry(kEntityScaleKey, segment.scale), floatEntry(kEntityWidthKey, 0.0f), floatEntry(kEntityHeightKey, 0.0f)};
                context.sendToPlayer(actor);
                continue;
            }
            const auto &old = trail_[i];
            if (old.rgb != segment.rgb || old.length != segment.length || old.scale != segment.scale) {
                SetActorDataPacket data;
                data.mRuntimeActorId = id;
                data.mMetadata.mEntries = {intEntry(kEntityVariantKey, segment.rgb),
                                           intEntry(kEntityMarkVariantKey, segment.length),
                                           floatEntry(kEntityScaleKey, segment.scale)};
                context.sendToPlayer(data);
            }
            if (old.at.x != segment.at.x || old.at.y != segment.at.y || old.at.z != segment.at.z ||
                old.yaw != segment.yaw || old.pitch != segment.pitch) {
                MoveActorAbsolutePacket move;
                move.mRuntimeActorId = id;
                move.mPosition = segment.at;
                move.mRotation = {segment.pitch, segment.yaw, segment.yaw};
                move.mTeleported = true;
                context.sendToPlayer(move);
            }
        }
        for (size_t i = wanted.size(); i < trail_.size(); ++i) {
            RemoveActorPacket packet;
            packet.mUniqueActorId = static_cast<int64_t>(kSegmentIdBase | i);
            context.sendToPlayer(packet);
        }
        trail_ = std::move(wanted);
    }

    void hideMarker(ModuleContext &context) {
        if (!shown_) return;
        RemoveActorPacket packet;
        packet.mUniqueActorId = static_cast<int64_t>(kMarkerId);
        context.sendToPlayer(packet);
        shown_.reset();
    }

    static const Entity *entityAt(ModuleContext &context, const CombatVec &point) {
        const auto &world = context.world();
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (runtimeId == world.player().runtimeId || isDead(entity) || isNonCombatant(entity.identifier)) continue;
            const auto box = combatBox(context, entity);
            const auto feet = entity.feetPosition();
            if (std::fabs(point.x - feet.x) <= box.x / 2.0 && std::fabs(point.z - feet.z) <= box.z / 2.0 &&
                point.y >= feet.y && point.y <= feet.y + box.y) {
                return &entity;
            }
        }
        return nullptr;
    }

    TextSetting &lineColor_;
    TextSetting &outlineColor_;
    std::optional<Marker> shown_;
    std::vector<Segment> trail_;
    bool drawing_ = false;
    Clock::time_point startedAt_{};
};

SOLAR_MODULE(Trajectories);

}
}
