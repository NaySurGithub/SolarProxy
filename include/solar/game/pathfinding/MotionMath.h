#pragma once

#include "solar/game/pathfinding/MovementSimulator.h"

#include <cstdint>
#include <vector>

namespace solar::motion {

inline constexpr float AirFriction = 0.91f;
inline constexpr float NormalGravity = 0.08f;
inline constexpr float SlowFallingGravity = 0.01f;
inline constexpr float GravityMultiplier = 0.98f;
inline constexpr float LevitationMultiplier = 0.05f;
inline constexpr float StepHeight = 0.6f;
inline constexpr float ClimbSpeed = 0.2f;
inline constexpr float HoneyJumpFactor = 0.5f;
inline constexpr float JumpVelocity = 0.42f;
inline constexpr float JumpBoostStep = 0.1f;
inline constexpr float SprintJumpImpulse = 0.2f;
inline constexpr float WalkAirSpeed = 0.02f;
inline constexpr float SprintAirSpeed = 0.026f;
inline constexpr float SprintSpeedMultiplier = 1.3f;
inline constexpr float SoulSandSpeed = 0.543f;
inline constexpr float SoulSpeedPerLevel = 0.105f;
inline constexpr float DepthStriderDrag = 0.546f;
inline constexpr int32_t DepthStriderMaxLevel = 3;
inline constexpr float SwiftSneakPerLevel = 0.15f;
inline constexpr float BedBounce = 0.66f;
inline constexpr float BedBounceLimit = 1.0f;
inline constexpr float StandingHeight = 1.8f;
inline constexpr float SneakingHeight = 1.5f;
inline constexpr float LowPoseHeight = 0.6f;
inline constexpr float PoseFitInset = 1.0E-3f;
inline constexpr float GlideLift = 0.75f;
inline constexpr float GlideFallConversion = 0.1f;
inline constexpr float GlideClimbConversion = 0.04f;
inline constexpr float GlideClimbBoost = 3.2f;
inline constexpr float GlideAlignment = 0.1f;
inline constexpr float GlideHorizontalDrag = 0.99f;
inline constexpr float GlideVerticalDrag = 0.98f;
inline constexpr float SneakInput = 0.3f;

inline constexpr float ItemUseInput = 0.35f;
inline constexpr int32_t JumpDelayTicks = 10;
inline constexpr float CollisionEpsilon = 1.0E-5f;
inline constexpr float PenetrationEpsilonSquared = 1.0E-11f;
inline constexpr float EdgeInset = 0.025f;
inline constexpr float EdgeStep = 0.05f;
inline constexpr float WaterAcceleration = 0.02f;
inline constexpr float WaterDrag = 0.8f;
inline constexpr float WaterFastDrag = 0.9f;
inline constexpr float WaterAscent = 0.04f;
inline constexpr float WaterGravity = 0.02f;
inline constexpr float SwimlessWaterGravity = 0.005f;
inline constexpr float LedgeClimb = 0.3f;
inline constexpr float LavaDrag = 0.5f;
inline constexpr float FluidHorizontalInset = 0.001f;
inline constexpr float FluidVerticalInset = 0.40099999f;
inline constexpr int32_t FlyToggleWindow = 7;
inline constexpr float RiptideLift = 1.1999999f;
inline constexpr int32_t SpinAttackTicks = 20;
inline constexpr int32_t SkyCheckTop = 320;
inline constexpr float Pi = 3.1415927f;
inline constexpr int32_t GameSpectator = 6;

void prepareSineTable();
float sine(float value);
float cosine(float value);

bool boundedQuery(const CollisionBox &box);
int32_t floorInt(float value);
CollisionBox offset(const CollisionBox &box, const MotionVector &vector);
CollisionBox grow(const CollisionBox &box, float x, float y, float z);

CollisionBox extend(const CollisionBox &box, const MotionVector &vector);
MotionVector feetOf(const CollisionBox &box);

MotionVector clipAll(const std::vector<CollisionBox> &collisions, const CollisionBox &moving, MotionVector movement,
                     bool oneWay, float *penetration);

}
