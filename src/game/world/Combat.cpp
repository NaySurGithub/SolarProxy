#include "solar/game/world/Combat.h"

#include "solar/core/ChatStyle.h"
#include "solar/game/pathfinding/NavigationWorld.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"

#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/TextPacket.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <random>
#include <set>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds kCombatTargetExpiry{8};
constexpr std::chrono::seconds kClickWindow{1};
constexpr size_t kClickHistory = 50;
constexpr size_t kCritBufferSize = 2;
constexpr double kMaceSwapMinimumFall = 1.5;
constexpr double kMaceDamageMaximumFall = 22.361;
const std::string kMace = "minecraft:mace";

double javaAttackSpeed(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    if (const auto colon = name.find(':'); colon != std::string::npos) {
        name = name.substr(colon + 1);
    }
    const auto endsWith = [&name](const std::string &suffix) {
        return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    const auto material = [&name](const std::string &suffix) {
        return name.substr(0, name.size() - suffix.size());
    };
    if (name == "mace") {
        return 0.6;
    }
    if (name == "trident") {
        return 1.1;
    }
    if (endsWith("_sword") || endsWith("_spear")) {
        return 1.6;
    }
    if (endsWith("_pickaxe")) {
        return 1.2;
    }
    if (endsWith("_shovel")) {
        return 1.0;
    }
    if (endsWith("_axe")) {
        const auto tier = material("_axe");
        if (tier == "wooden" || tier == "stone") {
            return 0.8;
        }
        if (tier == "iron") {
            return 0.9;
        }
        if (tier == "golden" || tier == "diamond" || tier == "netherite") {
            return 1.0;
        }
    }
    if (endsWith("_hoe")) {
        const auto tier = material("_hoe");
        if (tier == "wooden" || tier == "golden") {
            return 1.0;
        }
        if (tier == "stone") {
            return 2.0;
        }
        if (tier == "iron") {
            return 3.0;
        }
        if (tier == "diamond" || tier == "netherite") {
            return 4.0;
        }
    }
    return 4.0;
}
constexpr size_t kAttackHistory = 64;
constexpr double kSurvivalReach = 3.5;
constexpr double kCreativeReach = 5.0;
constexpr double kMinimumReach = 1.0;
constexpr double kMaximumReach = 10.0;
constexpr double kMaximumHitBoxGrowth = 3.0;
constexpr double kMinimumBotSize = 0.2;
constexpr int64_t kInvisibleFlag = int64_t{1} << 5;
constexpr double kPi = 3.14159265358979323846;
constexpr int32_t kAttackAction = 1;
const std::string kSwingSource = "attack";

std::mt19937 &clickRandom() {
    static thread_local std::mt19937 generator{std::random_device{}()};
    return generator;
}

bool openBlock(const std::string &name) {
    return name.empty() || name == "minecraft:air" || name == "minecraft:water" || name == "minecraft:flowing_water" ||
           name == "minecraft:lava" || name == "minecraft:flowing_lava";
}

size_t clicksWithinWindow(const std::deque<Clock::time_point> &times) {
    const auto now = Clock::now();
    return static_cast<size_t>(std::count_if(times.begin(), times.end(), [now](Clock::time_point click) {
        return now - click <= kClickWindow;
    }));
}

void remember(std::deque<Clock::time_point> &times, Clock::time_point now) {
    times.push_back(now);
    while (times.size() > kClickHistory) {
        times.pop_front();
    }
}

}

CombatVec CombatVec::operator+(const CombatVec &other) const {
    return {x + other.x, y + other.y, z + other.z};
}

CombatVec CombatVec::operator-(const CombatVec &other) const {
    return {x - other.x, y - other.y, z - other.z};
}

CombatVec CombatVec::operator*(double scale) const {
    return {x * scale, y * scale, z * scale};
}

double CombatVec::operator[](int axis) const {
    return axis == 0 ? x : axis == 1 ? y : z;
}

double CombatVec::dot(const CombatVec &other) const {
    return x * other.x + y * other.y + z * other.z;
}

CombatVec toCombatVec(const Vector3f &value) {
    return {value.x, value.y, value.z};
}

CombatVec lookDirection(double yawDegrees, double pitchDegrees) {
    const double yaw = yawDegrees * kPi / 180.0;
    const double pitch = pitchDegrees * kPi / 180.0;
    const CombatVec direction{-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    const double length = std::sqrt(direction.dot(direction));
    return length > 0.0 ? direction * (1.0 / length) : direction;
}

std::optional<std::pair<double, CombatVec>> rayHitsBox(const CombatVec &origin, const CombatVec &direction,
                                                        const CombatVec &minimum, const CombatVec &maximum,
                                                        double limit) {
    double nearest = 0.0;
    double farthest = limit;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-9) {
            if (origin[axis] < minimum[axis] || origin[axis] > maximum[axis]) {
                return std::nullopt;
            }
            continue;
        }
        double first = (minimum[axis] - origin[axis]) / direction[axis];
        double second = (maximum[axis] - origin[axis]) / direction[axis];
        if (first > second) {
            std::swap(first, second);
        }
        nearest = std::max(nearest, first);
        farthest = std::min(farthest, second);
        if (nearest > farthest) {
            return std::nullopt;
        }
    }
    if (nearest < 0.0 || nearest > limit) {
        return std::nullopt;
    }
    return std::make_pair(nearest, origin + direction * nearest);
}

std::optional<EntityHit> rayEntity(ModuleContext &context, const CombatVec &origin, const CombatVec &direction,
                                   double limit,
                                   const std::function<std::optional<CombatVec>(const Entity &)> &box) {
    std::optional<EntityHit> nearest;
    for (const auto &[runtimeId, entity] : context.world().entities()) {
        if (runtimeId == context.world().player().runtimeId) {
            continue;
        }
        const auto size = box(entity);
        if (!size) {
            continue;
        }
        const CombatVec feet = toCombatVec(entity.feetPosition());
        const double halfX = size->x / 2.0;
        const double halfZ = size->z / 2.0;
        const auto found = rayHitsBox(origin, direction, {feet.x - halfX, feet.y, feet.z - halfZ},
                                      {feet.x + halfX, feet.y + size->y, feet.z + halfZ}, limit);
        if (found && (!nearest || found->first < nearest->distance)) {
            nearest = EntityHit{&entity, found->second, found->first};
        }
    }
    return nearest;
}

Vector3f clickOffset(const EntityHit &hit) {
    const CombatVec offset = hit.point - toCombatVec(hit.entity->feetPosition());
    return {static_cast<float>(offset.x), static_cast<float>(offset.y), static_cast<float>(offset.z)};
}

bool solidAt(ModuleContext &context, const CombatVec &point) {
    const auto lookup = context.blocks().blockAt(static_cast<int>(std::floor(point.x)),
                                                 static_cast<int>(std::floor(point.y)),
                                                 static_cast<int>(std::floor(point.z)));
    return lookup.found() && !openBlock(lookup.state->name);
}

bool reachPathBlocked(ModuleContext &context, const CombatVec &origin, const CombatVec &direction, double distance) {
    for (double travelled = 0.1; travelled + 0.05 < distance; travelled += 0.1) {
        if (solidAt(context, origin + direction * travelled)) {
            return true;
        }
    }
    return false;
}

bool hasUnobstructedPath(ModuleContext &context, const Entity &target) {
    const CombatVec origin = toCombatVec(context.world().player().position);
    const CombatVec destination = toCombatVec(target.feetPosition()) + CombatVec{0.0, target.height * 0.5, 0.0};
    const CombatVec delta = destination - origin;
    const double distance = std::sqrt(delta.dot(delta));
    if (distance <= 0.001) {
        return true;
    }
    return !reachPathBlocked(context, origin, delta * (1.0 / distance), distance);
}

bool blockOccupied(ModuleContext &context, int x, int y, int z) {
    const auto intersects = [x, y, z](const CombatVec &at, double width, double height) {
        const double half = std::max(width, static_cast<double>(kDefaultEntityWidth)) / 2.0;
        const double tall = std::max(height, static_cast<double>(kDefaultEntityHeight));
        return at.x + half > x && at.x - half < x + 1 && at.y + tall > y && at.y < y + 1 && at.z + half > z &&
               at.z - half < z + 1;
    };
    if (intersects(toCombatVec(context.world().player().feetPosition()), kDefaultEntityWidth, kDefaultEntityHeight)) {
        return true;
    }
    for (const auto &[runtimeId, entity] : context.world().entities()) {
        if (!isDead(entity) && intersects(toCombatVec(entity.feetPosition()), entity.width, entity.height)) {
            return true;
        }
    }
    return false;
}

std::pair<double, double> yawPitchTowards(const CombatVec &delta) {
    double yaw = -std::atan2(delta.x, delta.z) * 180.0 / kPi;
    if (yaw < 0.0) {
        yaw += 360.0;
    }
    const double pitch = -std::atan2(delta.y, std::sqrt(delta.x * delta.x + delta.z * delta.z)) * 180.0 / kPi;
    return {yaw, pitch};
}

bool meleePathBlocked(ModuleContext &context, const CombatVec &origin, const CombatVec &direction, double distance) {
    const NavigationWorld terrain(context.blocks());
    std::optional<BlockPos> last;
    for (double travelled = 0.0; travelled <= distance; travelled += 0.05) {
        const auto point = origin + direction * travelled;
        const BlockPos block{static_cast<int>(std::floor(point.x)), static_cast<int>(std::floor(point.y)),
                             static_cast<int>(std::floor(point.z))};
        if (last && *last == block) {
            continue;
        }
        last = block;
        for (const auto &box : terrain.boxes(block)) {
            if (rayHitsBox(origin, direction, {box.minX, box.minY, box.minZ}, {box.maxX, box.maxY, box.maxZ},
                           distance)) {
                return true;
            }
        }
    }
    return false;
}

bool isNonCombatant(const std::string &identifier) {
    static const std::set<std::string> kTypes = {
        "minecraft:agent",           "minecraft:undefined_test_only", "minecraft:item",
        "minecraft:moving_block",    "minecraft:xp_bottle",           "minecraft:xp_orb",
        "minecraft:eye_of_ender_signal", "minecraft:fireworks_rocket", "minecraft:thrown_trident",
        "minecraft:fishing_hook",    "minecraft:chalkboard",          "minecraft:dragon_fireball",
        "minecraft:arrow",           "minecraft:snowball",            "minecraft:egg",
        "minecraft:splash_potion",   "minecraft:ender_pearl",         "minecraft:lightning_bolt",
        "minecraft:small_fireball",  "minecraft:area_effect_cloud",   "minecraft:lingering_potion",
        "minecraft:evocation_fang",  "minecraft:ice_bomb",            "minecraft:shield",
        "minecraft:ominous_item_spawner", "minecraft:fireball",       "minecraft:wither_skull"};
    return kTypes.count(identifier) != 0;
}

bool isWeapon(std::string identifier) {
    std::transform(identifier.begin(), identifier.end(), identifier.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    const auto separator = identifier.find(':');
    if (separator != std::string::npos) {
        identifier = identifier.substr(separator + 1);
    }
    for (const std::string weapon : {"sword", "axe", "mace", "trident", "spear", "epee"}) {
        const std::string suffix = "_" + weapon;
        if (identifier == weapon || identifier.rfind(weapon + "_", 0) == 0 ||
            (identifier.size() >= suffix.size() &&
             identifier.compare(identifier.size() - suffix.size(), suffix.size(), suffix) == 0)) {
            return true;
        }
    }
    return false;
}

bool isCombatBot(ModuleContext &context, const Entity &entity) {
    if (!moduleEnabled(context, "anti_bot")) {
        return false;
    }
    return (entity.flags & kInvisibleFlag) != 0 || entity.width < kMinimumBotSize || entity.height < kMinimumBotSize;
}

bool isDead(const Entity &entity) {
    return entity.health && *entity.health <= 0.0f;
}

const Entity *nearestPlayerTarget(ModuleContext &context, double distance) {
    const auto &world = context.world();
    const auto &origin = world.player().position;
    const Entity *best = nullptr;
    double bestDistance = distance * distance;
    for (const auto &[runtimeId, entity] : world.entities()) {
        if (runtimeId == world.player().runtimeId || !entity.isPlayer() || isDead(entity) ||
            context.friends().contains(entity)) {
            continue;
        }
        const double x = entity.position.x - origin.x;
        const double y = entity.position.y - origin.y;
        const double z = entity.position.z - origin.z;
        const double current = x * x + y * y + z * z;
        if (current <= bestDistance) {
            bestDistance = current;
            best = &entity;
        }
    }
    return best;
}

double reachDistance(ModuleContext &context) {
    if (moduleEnabled(context, "reach")) {
        return std::clamp(moduleNumber(context, "reach", "distance", kMinimumReach), kMinimumReach, kMaximumReach);
    }
    return context.world().player().gameMode == 1 ? kCreativeReach : kSurvivalReach;
}

bool hitBoxTargets(ModuleContext &context, const Entity &entity) {
    if (entity.runtimeId == context.world().player().runtimeId || !entity.isPlayer() || isDead(entity)) {
        return false;
    }
    return moduleSetting(context, "hit_box", "ignore_friends") != std::string("on") ||
           !context.friends().contains(entity);
}

CombatVec hitBoxGrowth(ModuleContext &context) {
    return {std::clamp(moduleNumber(context, "hit_box", "x", 0.0), 0.0, kMaximumHitBoxGrowth),
            std::clamp(moduleNumber(context, "hit_box", "y", 0.0), 0.0, kMaximumHitBoxGrowth),
            std::clamp(moduleNumber(context, "hit_box", "z", 0.0), 0.0, kMaximumHitBoxGrowth)};
}

CombatVec hitBoxSize(ModuleContext &context, const Entity &entity) {
    const auto growth = hitBoxGrowth(context);
    return {entity.width + growth.x, entity.height + growth.y, entity.width + growth.z};
}

double hitBoxMargin(ModuleContext &context) {
    if (!moduleEnabled(context, "hit_box")) {
        return 0.0;
    }
    const auto growth = hitBoxGrowth(context);
    return std::max({growth.x, growth.y, growth.z});
}

double hitBoxForwardGrowth(ModuleContext &context, const CombatVec &direction) {
    const auto growth = hitBoxGrowth(context);
    const double horizontal = std::hypot(direction.x, direction.z);
    if (horizontal < 1e-9) {
        return 0.0;
    }
    return (direction.x * direction.x * growth.x + direction.z * direction.z * growth.z) /
           (horizontal * horizontal) / 2.0;
}

CombatVec combatBox(ModuleContext &context, const Entity &entity) {
    if (moduleEnabled(context, "hit_box") && hitBoxTargets(context, entity)) {
        return hitBoxSize(context, entity);
    }
    return {entity.width, entity.height, entity.width};
}

double fluctuatedCps(int cps) {
    std::uniform_real_distribution<double> fluctuation(-1.0, 1.0);
    return std::clamp(cps + fluctuation(clickRandom()), 1.0, 255.0);
}

std::chrono::steady_clock::duration javaAttackCooldown(ModuleContext &context) {
    const double charge = std::clamp(moduleNumber(context, "java_mode", "delay_pct", 100.0) / 100.0, 0.01, 1.0);
    return std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(charge / javaAttackSpeed(itemIdentifier(context.inventory().heldItem()))));
}

std::chrono::steady_clock::duration clickCooldown(ModuleContext &context, int cps) {
    if (moduleEnabled(context, "java_mode")) {
        return javaAttackCooldown(context);
    }
    return std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(1.0 / fluctuatedCps(cps)));
}

void registerClick(ModuleContext &context, bool manual) {
    auto &automation = context.automation();
    const auto now = Clock::now();
    if (manual) {
        remember(automation.manualClicks, now);
    }
    remember(automation.clicks, now);
    if (!moduleEnabled(context, "cps_counter")) {
        return;
    }
    const auto cps = clicksWithinWindow(manual ? automation.manualClicks : automation.clicks);
    TextPacket popup;
    popup.mType = TextPacket::Type::JukeboxPopup;
    popup.mNeedsTranslation = false;
    popup.mMessage = chat::code('6') + "CPS: " + chat::code('f') + std::to_string(cps);
    context.sendToPlayer(popup);
}

void swingArm(ModuleContext &context) {
    AnimatePacket animation;
    animation.mAction = AnimatePacket::Action::SwingArm;
    animation.mRuntimeActorId = context.world().player().runtimeId;
    animation.mData = 0.0f;
    animation.mSwingSource = kSwingSource;
    context.sendToPlayer(animation);
    context.sendToServer(animation);
}

const Entity *clientAttackTarget(ModuleContext &context, const InventoryTransactionPacket &packet) {
    if (packet.mTransactionType != InventoryTransactionType::ItemUseOnEntity || packet.mActionType != kAttackAction) {
        return nullptr;
    }
    const auto *entity = context.world().entity(static_cast<uint64_t>(packet.mRuntimeActorId));
    return entity == nullptr || isDead(*entity) ? nullptr : entity;
}

void recordAttack(ModuleContext &context, uint64_t target, int slot) {
    auto &automation = context.automation();
    automation.attacks.push_back({++automation.attackSerial, target, slot});
    while (automation.attacks.size() > kAttackHistory) {
        automation.attacks.pop_front();
    }
}

std::vector<AttackRecord> attacksSince(ModuleContext &context, uint64_t &cursor) {
    std::vector<AttackRecord> result;
    for (const auto &record : context.automation().attacks) {
        if (record.serial > cursor) {
            result.push_back(record);
        }
    }
    cursor = context.automation().attackSerial;
    return result;
}

bool sightClear(ModuleContext &context, const CombatVec &from, const CombatVec &to) {
    const CombatVec delta = to - from;
    const double distance = std::sqrt(delta.dot(delta));
    if (distance == 0.0) {
        return true;
    }
    const int steps = std::max(1, static_cast<int>(std::ceil(distance * 4.0)));
    std::optional<std::array<int, 3>> last;
    for (int index = 1; index < steps; ++index) {
        const CombatVec point = from + delta * (static_cast<double>(index) / steps);
        const std::array<int, 3> block = {static_cast<int>(std::floor(point.x)), static_cast<int>(std::floor(point.y)),
                                          static_cast<int>(std::floor(point.z))};
        if (last && *last == block) {
            continue;
        }
        last = block;
        if (solidAt(context, point)) {
            return false;
        }
    }
    return true;
}

void ServerAim::face(ModuleContext &context, const CombatVec &point, const std::string &mode) {
    if (mode == kOff) {
        return;
    }
    if (mode == kClientSide) {
        const auto &player = context.world().player();
        const auto [yaw, pitch] = yawPitchTowards(point - toCombatVec(player.position));
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
        move.mPosition = player.position;
        move.mRotation = {static_cast<float>(pitch), static_cast<float>(yaw), static_cast<float>(yaw)};
        move.mMode = MovePlayerMode::HeadRotation;
        move.mOnGround = player.onGround;
        context.sendToPlayer(move);
        return;
    }
    point_ = point;
    packets_ = mode == kPacketSpam ? 2 : 1;
}

bool ServerAim::apply(PlayerAuthInputPacket &packet) {
    if (!point_) {
        return false;
    }
    faceTowards(packet, {packet.mPosition.x, packet.mPosition.y, packet.mPosition.z},
                {static_cast<float>(point_->x), static_cast<float>(point_->y), static_cast<float>(point_->z)});
    if (--packets_ <= 0) {
        point_.reset();
    }
    return true;
}

void ServerAim::reset() {
    point_.reset();
    packets_ = 0;
}

void attackEntity(ModuleContext &context, const Entity &target, const Vector3f &click) {
    if (maceDamageAttack(context, target) || maceSwapAttack(context, target)) {
        return;
    }
    registerClick(context, true);
    markCombatTarget(context, target);
    if (bufferCritAttack(context, target)) {
        return;
    }
    sendAttack(context, target, click);
}

void sendAttack(ModuleContext &context, const Entity &target, const Vector3f &click) {
    const auto &inventory = context.inventory();
    context.sendToServer(attackTransaction(target.runtimeId, inventory.selectedSlot(), inventory.heldItem(),
                                           context.world().player().position, click));
    context.automation().backtrackRequest = target.runtimeId;
    recordAttack(context, target.runtimeId, inventory.selectedSlot());
}

static std::optional<int> maceSlot(ModuleContext &context) {
    return context.inventory().findSlot(0, Inventory::kHotbarSize, [](const ItemStack &item) {
        return item.mCount > 0 && itemIdentifier(item) == kMace;
    });
}

bool maceSwapAttack(ModuleContext &context, const Entity &target) {
    if (!moduleEnabled(context, "mace_swap")) {
        return false;
    }
    auto &inventory = context.inventory();
    const int current = inventory.selectedSlot();
    const auto &player = context.world().player();
    if (current >= Inventory::kHotbarSize || player.onGround || player.fallDistance < kMaceSwapMinimumFall) {
        return false;
    }
    const auto slot = maceSlot(context);
    if (!slot || *slot == current) {
        return false;
    }
    registerClick(context, true);
    markCombatTarget(context, target);
    inventory.equip(*slot, true);
    if (!bufferCritAttack(context, target)) {
        sendAttack(context, target);
    }
    inventory.equip(current, true);
    return true;
}

bool maceDamageAttack(ModuleContext &context, const Entity &target) {
    if (!moduleEnabled(context, "mace_damage")) {
        return false;
    }
    const auto &held = context.inventory().heldItem();
    if (held.mCount <= 0 || itemIdentifier(held) != kMace) {
        return false;
    }
    const auto &player = context.world().player();
    const double fall = player.fallDistance;
    const double targetFall = std::min(kMaceDamageMaximumFall, std::ceil(player.health) + 1.9);
    auto &run = context.automation().maceDamage;
    if (targetFall <= fall || run.active) {
        return false;
    }
    run.active = true;
    run.target = target.runtimeId;
    run.origin = {player.position.x, player.position.y, player.position.z};
    run.current = run.origin;
    run.rise = targetFall - fall;
    run.phase = 0;
    run.lastTick = player.tick;
    run.nextStep = Clock::now();
    return true;
}

bool bufferCritAttack(ModuleContext &context, const Entity &target) {
    if (!moduleEnabled(context, "auto_crit") || !target.isPlayer()) {
        return false;
    }
    if (moduleSetting(context, "auto_crit", "apply_to_friends") != "on" && context.friends().contains(target)) {
        return false;
    }
    auto &buffer = context.automation().critAttacks;
    if (buffer.size() >= kCritBufferSize) {
        return true;
    }
    CritAttack attack;
    attack.target = target.runtimeId;
    attack.tick = context.world().player().tick;
    buffer.push_back(attack);
    return true;
}

void markCombatTarget(ModuleContext &context, const Entity &entity) {
    if (!entity.isPlayer()) {
        return;
    }
    auto &automation = context.automation();
    automation.combatTarget = entity.runtimeId;
    automation.combatTargetSince = Clock::now();
}

const Entity *combatTarget(ModuleContext &context) {
    auto &automation = context.automation();
    if (automation.combatTarget == 0) {
        return nullptr;
    }
    const auto runtimeId = automation.combatTarget;
    if (Clock::now() - automation.combatTargetSince > kCombatTargetExpiry) {
        clearCombatTarget(context, runtimeId);
        return nullptr;
    }
    const auto *entity = context.world().entity(runtimeId);
    if (entity == nullptr || !entity->isPlayer() || isDead(*entity)) {
        clearCombatTarget(context, runtimeId);
        return nullptr;
    }
    return entity;
}

void clearCombatTarget(ModuleContext &context, uint64_t runtimeId) {
    auto &automation = context.automation();
    if (runtimeId != 0 && automation.combatTarget == runtimeId) {
        automation.combatTarget = 0;
        automation.combatTargetSince = {};
    }
}

int64_t oomphTick(ModuleContext &context, int64_t candidate) {
    auto &automation = context.automation();
    if (automation.oomphTick == 0) {
        automation.oomphTick = candidate == 0 ? std::max<int64_t>(1, context.world().player().tick) : candidate;
    }
    return automation.oomphTick;
}

bool oomphActive(ModuleContext &context) {
    return moduleEnabled(context, "disabler") && moduleSetting(context, "disabler", "mode") == std::string("oomph") &&
           moduleEnabled(context, "kill_aura");
}

bool moduleEnabled(ModuleContext &context, const char *id) {
    auto *host = context.moduleHost();
    auto *module = host == nullptr ? nullptr : host->find(id);
    return module != nullptr && host->isEnabled(*module);
}

std::optional<std::string> moduleSetting(ModuleContext &context, const char *id, const char *key) {
    auto *host = context.moduleHost();
    auto *module = host == nullptr ? nullptr : host->find(id);
    auto *setting = module == nullptr ? nullptr : module->findSetting(key);
    if (setting == nullptr) {
        return std::nullopt;
    }
    return setting->valueText();
}

double moduleNumber(ModuleContext &context, const char *id, const char *key, double fallback) {
    const auto value = moduleSetting(context, id, key);
    if (!value) {
        return fallback;
    }
    try {
        return std::stod(*value);
    } catch (const std::exception &) {
        return fallback;
    }
}

}
