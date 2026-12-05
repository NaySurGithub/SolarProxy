#pragma once

#include "solar/game/pathfinding/NavigationTypes.h"
#include "solar/game/pathfinding/PathfindRequest.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class PlayerAuthInputPacket;

namespace solar {

class ModuleContext;
enum class PathfindState { Idle, Searching, Moving, Waiting, Mining, Paused, Arrived, Failed };

struct PathfindControllerOptions {
    PathOptions path;
    double followDistance = 2.0;
    double maximumDistance = 256.0;
    std::chrono::milliseconds repathInterval{750};
    std::chrono::seconds stuckTimeout{15};
    bool pauseOnManualInput = true;
    bool patrolLoop = true;
};

class PathfindController {
public:
    PathfindController();
    ~PathfindController();
    PathfindController(const PathfindController &) = delete;
    PathfindController &operator=(const PathfindController &) = delete;

    bool start(ModuleContext &context, const PathfindRequest &request,
               const PathfindControllerOptions &options, std::string &error);
    void tick(ModuleContext &context);
    void onInput(ModuleContext &context, const PlayerAuthInputPacket &packet);
    void onWorldReset(ModuleContext &context);
    void pause(ModuleContext &context, const std::string &reason = "Paused");
    bool resume(ModuleContext &context, std::string &error);
    void stop(ModuleContext &context, const std::string &reason = "Stopped");

    PathfindState state() const;
    std::string status() const;
    const std::string &detail() const;
    std::optional<Position> destination() const;
    std::optional<BlockPos> breakTarget(ModuleContext &context) const;
    std::vector<Position> path(ModuleContext &context) const;
    bool active() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
