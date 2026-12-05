#pragma once

#include "solar/game/world/Entity.h"
#include "solar/interface/module/ModuleContext.h"

#include "Core/Math/Vector3f.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace solar {

struct CombatVec {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    CombatVec operator+(const CombatVec &other) const;
    CombatVec operator-(const CombatVec &other) const;
    CombatVec operator*(double scale) const;
    double operator[](int axis) const;
    double dot(const CombatVec &other) const;
};

struct EntityHit {
    const Entity *entity = nullptr;
    CombatVec point;
    double distance = 0.0;
};

CombatVec toCombatVec(const Vector3f &value);
CombatVec lookDirection(double yawDegrees, double pitchDegrees);
std::optional<std::pair<double, CombatVec>> rayHitsBox(const CombatVec &origin, const CombatVec &direction,
                                                        const CombatVec &minimum, const CombatVec &maximum,
                                                        double limit);
std::optional<EntityHit> rayEntity(ModuleContext &context, const CombatVec &origin, const CombatVec &direction,
                                   double limit,
                                   const std::function<std::optional<CombatVec>(const Entity &)> &box);
Vector3f clickOffset(const EntityHit &hit);
std::pair<double, double> yawPitchTowards(const CombatVec &delta);
bool solidAt(ModuleContext &context, const CombatVec &point);
bool hasUnobstructedPath(ModuleContext &context, const Entity &target);
bool blockOccupied(ModuleContext &context, int x, int y, int z);
bool reachPathBlocked(ModuleContext &context, const CombatVec &origin, const CombatVec &direction, double distance);
bool meleePathBlocked(ModuleContext &context, const CombatVec &origin, const CombatVec &direction, double distance);

bool isNonCombatant(const std::string &identifier);
bool isWeapon(std::string identifier);
bool isCombatBot(ModuleContext &context, const Entity &entity);
bool isDead(const Entity &entity);
const Entity *nearestPlayerTarget(ModuleContext &context, double distance);
double reachDistance(ModuleContext &context);
bool hitBoxTargets(ModuleContext &context, const Entity &entity);
CombatVec hitBoxSize(ModuleContext &context, const Entity &entity);
double hitBoxMargin(ModuleContext &context);
double hitBoxForwardGrowth(ModuleContext &context, const CombatVec &direction);
CombatVec combatBox(ModuleContext &context, const Entity &entity);
double fluctuatedCps(int cps);

std::chrono::steady_clock::duration javaAttackCooldown(ModuleContext &context);
std::chrono::steady_clock::duration clickCooldown(ModuleContext &context, int cps);
void registerClick(ModuleContext &context, bool manual);
void swingArm(ModuleContext &context);
const Entity *clientAttackTarget(ModuleContext &context, const InventoryTransactionPacket &packet);
void recordAttack(ModuleContext &context, uint64_t target, int slot);
std::vector<AttackRecord> attacksSince(ModuleContext &context, uint64_t &cursor);
bool sightClear(ModuleContext &context, const CombatVec &from, const CombatVec &to);

class ServerAim {
public:
    static constexpr const char *kOff = "Off";
    static constexpr const char *kServerSide = "Server-Side";
    static constexpr const char *kClientSide = "Client-Side";
    static constexpr const char *kPacketSpam = "Packet Spam";

    void face(ModuleContext &context, const CombatVec &point, const std::string &mode);
    bool apply(PlayerAuthInputPacket &packet);
    void reset();

private:
    std::optional<CombatVec> point_;
    int packets_ = 0;
};
void attackEntity(ModuleContext &context, const Entity &target, const Vector3f &click = {0.0f, 0.9f, 0.0f});
void sendAttack(ModuleContext &context, const Entity &target, const Vector3f &click = {0.0f, 0.9f, 0.0f});
bool bufferCritAttack(ModuleContext &context, const Entity &target);
bool maceSwapAttack(ModuleContext &context, const Entity &target);
bool maceDamageAttack(ModuleContext &context, const Entity &target);

void markCombatTarget(ModuleContext &context, const Entity &entity);
const Entity *combatTarget(ModuleContext &context);
void clearCombatTarget(ModuleContext &context, uint64_t runtimeId);

int64_t oomphTick(ModuleContext &context, int64_t candidate);
bool oomphActive(ModuleContext &context);
bool moduleEnabled(ModuleContext &context, const char *id);
std::optional<std::string> moduleSetting(ModuleContext &context, const char *id, const char *key);
double moduleNumber(ModuleContext &context, const char *id, const char *key, double fallback);

}
