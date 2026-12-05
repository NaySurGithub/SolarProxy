#pragma once

#include "solar/game/world/Coordinates.h"

#include <optional>
#include <string>
#include <vector>

namespace solar {

enum class PathfindMode { GoTo, Follow, Mine, Explore, Patrol, Chop };

inline bool miningMode(PathfindMode mode) { return mode == PathfindMode::Mine || mode == PathfindMode::Chop; }
enum class PathfindCommandKind { Start, Pause, Resume, Stop, Status };

struct PathfindRequest {
    PathfindMode mode = PathfindMode::GoTo;
    Position destination{};
    BlockPos block{};
    std::string target;
    std::vector<std::string> waypoints;
    bool hasCoordinates = false;
};

struct PathfindCommand {
    PathfindCommandKind kind = PathfindCommandKind::Start;
    PathfindRequest request;
};

std::string pathfindModeName(PathfindMode mode);
std::optional<PathfindCommand> parsePathfindCommand(const std::vector<std::string> &arguments, std::string &error);

}
