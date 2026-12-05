#include "solar/game/pathfinding/PathfindRequest.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
void require(bool value, const std::string &message) {
    if (!value) throw std::runtime_error(message);
}

solar::PathfindCommand parse(std::vector<std::string> arguments) {
    std::string error = "stale error";
    auto command = solar::parsePathfindCommand(arguments, error);
    require(command.has_value(), "Expected valid command: " + error);
    require(error.empty(), "Successful parse must clear stale errors");
    return *command;
}

void rejects(std::vector<std::string> arguments) {
    std::string error;
    std::string display;
    for (const auto &argument : arguments) display += " [" + argument + "]";
    require(!solar::parsePathfindCommand(arguments, error), "Accepted invalid command:" + display);
    require(!error.empty(), "Rejected command must explain the failure");
}

void coordinates() {
    const auto command = parse({"goto", "-12.5", "64", "1e2"});
    require(command.kind == solar::PathfindCommandKind::Start, "Goto must start a task");
    require(command.request.mode == solar::PathfindMode::GoTo && command.request.hasCoordinates,
            "Goto must store coordinate destination");
    require(command.request.destination.x == -12.5 && command.request.destination.y == 64 &&
            command.request.destination.z == 100, "Goto must preserve feet coordinates");
    parse({"goto", "-30000000", "-64", "30000000"});
    for (const auto &token : {"nan", "inf", "-inf", "1e999", "1junk", "0x10", "", " 1", "1 ",
                              "~", "~12", "30000001", "2147483648", "-2147483649"}) {
        rejects({"goto", token, "64", "0"});
    }
    rejects({"goto", "0", "2147483648", "0"});
    rejects({"goto", "0", "64"});
    rejects({"goto", "0", "64", "0", "extra"});
}

void goals() {
    const auto waypoint = parse({"waypoint", " Home", "Base "});
    require(waypoint.request.mode == solar::PathfindMode::GoTo && !waypoint.request.hasCoordinates &&
            waypoint.request.target == "Home Base", "Waypoint must preserve names with spaces");
    require(parse({"follow", "nearest"}).request.target == "nearest", "Nearest follow target lost");
    require(parse({"follow", "Alice", "Smith"}).request.target == "Alice Smith", "Follow name lost");
    rejects({"waypoint"});
    rejects({"waypoint", " "});
    rejects({"follow"});
    const auto mine = parse({"mine", "-2", "64", "3"}).request;
    require(mine.mode == solar::PathfindMode::Mine && mine.hasCoordinates &&
            mine.block == solar::BlockPos{-2, 64, 3}, "Mine must preserve exact block position");
    rejects({"mine", "1.5", "64", "0"});
    require(parse({"mine", "STONE"}).request.target == "minecraft:stone", "Block namespace normalization failed");
    require(parse({"mine", "mod:raw_ore"}).request.target == "mod:raw_ore", "Custom namespace must survive");
    for (const auto &name : {"minecraft:", ":stone", "a:b:c", "stone block", "bad@name", "12"})
        rejects({"mine", name});
    rejects({"mine"});
    rejects({"mine", "stone", "extra"});
    for (const auto &direction : {"north", "south", "east", "west"}) {
        const auto explore = parse({"explore", direction}).request;
        require(explore.mode == solar::PathfindMode::Explore && !explore.hasCoordinates &&
                explore.target == direction, "Explore direction lost");
    }
    const auto explore = parse({"explore", "10", "65.5", "20"}).request;
    require(explore.hasCoordinates && explore.destination.y == 65.5, "Explore coordinate height lost");
    rejects({"explore", "up"});
    rejects({"explore", "north", "extra"});
    const auto patrol = parse({"patrol", "Home", "Base,", "Mine", "Entrance,", "Home", "Base"}).request;
    require(patrol.mode == solar::PathfindMode::Patrol &&
            patrol.waypoints == std::vector<std::string>{"Home Base", "Mine Entrance", "Home Base"},
            "Patrol must preserve order, repeated waypoints, and names with spaces");
    parse({"patrol", "Home"});
    for (const auto &names : {"", " ", ",Home", "Home,", "Home,,Mine", "Home, ,Mine"})
        rejects({"patrol", names});
    rejects({"patrol"});
}

void controls() {
    const std::vector<std::pair<std::string, solar::PathfindCommandKind>> commands = {
        {"pause", solar::PathfindCommandKind::Pause}, {"resume", solar::PathfindCommandKind::Resume},
        {"stop", solar::PathfindCommandKind::Stop}, {"status", solar::PathfindCommandKind::Status}
    };
    for (const auto &command : commands) {
        require(parse({command.first}).kind == command.second, "Control command kind incorrect");
        rejects({command.first, "extra"});
    }
    rejects({});
    rejects({"unknown"});
}
}

int main() {
    try {
        coordinates();
        goals();
        controls();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
