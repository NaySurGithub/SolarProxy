#pragma once

#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/MovementSimulator.h"
#include "solar/game/world/Coordinates.h"
#include "solar/game/world/MovementConstants.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace solar {

enum class PathActionKind { Break, Place };
enum class PathTravel { Walk, Sprint, Jump, Sneak, Swim, Climb };
enum class PathStatus { Idle, Searching, Found, Unreachable, Exhausted, Changed };
enum class PathExecutionStatus { Idle, Searching, Moving, Arrived, Failed, Cancelled };

struct PathAction {
    PathActionKind kind = PathActionKind::Break;
    BlockPos block;
    std::string item;
    int slot = -1;
    int ticks = 0;
    int cooldownTicks = 0;
};

struct PathChange {
    BlockPos block;
    bool solid = false;
};
using PathChanges = std::vector<PathChange>;

struct PathStep {
    MotionVector destination;
    PathTravel travel = PathTravel::Walk;
    std::vector<PathAction> actions;
    int ticks = 0;
    bool stop = false;
};

struct PathOptions {
    std::string controllerId = "pathfind";
    MiningToolPolicy toolPolicy = MiningToolPolicy::Any;
    bool allowBreaking = true;
    bool allowPlacement = false;
    bool allowSprint = true;
    bool allowJump = true;
    bool allowSwimming = true;
    bool allowClimbing = true;
    bool quietFailures = false;
    std::vector<std::string> protectedBlocks;
    std::vector<BlockPos> reservedBlocks;
    std::vector<std::string> placementBlocks;
    float maximumDrop = 3.0f;
    int maximumWaterDrop = 12;
    int margin = 24;
    size_t maximumNodes = 12000;
    size_t maximumChanges = 32;
    int maximumEdgeTicks = 100;
    int maximumBreakTicks = 1200;
    int maximumJumpSpan = 4;
    int placementTicks = 4;
    int acknowledgementTicks = 60;
    float turnDegreesPerTick = 24.0f;
    float arrivalTolerance = 0.12f;
    float passTolerance = 0.45f;
    float passHeight = 0.6f;
    float stopSpeed = 0.025f;
    float heuristicWeight = 1.0f;
    std::chrono::microseconds searchBudget{6000};
    std::chrono::microseconds coarseBudget{2000};
};

struct PathMaterial {
    std::string item;
    int count = 0;
};

struct BlockAim {
    BlockPos block;
    MotionVector point;
    int face = 0;
    float distance = 0.0f;
    MotionVector lookPoint;
};

}
