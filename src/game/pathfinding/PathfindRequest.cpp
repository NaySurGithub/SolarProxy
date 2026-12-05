#include "solar/game/pathfinding/PathfindRequest.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace solar {
namespace {

std::string trim(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string joined(const std::vector<std::string> &arguments, size_t first) {
    std::string result;
    for (size_t i = first; i < arguments.size(); ++i) {
        if (i != first) result += ' ';
        result += arguments[i];
    }
    return trim(result);
}

bool coordinates(const std::vector<std::string> &arguments, Position &position,
                 bool blocks, std::string &error) {
    if (arguments.size() != 4) {
        error = "Expected exactly three coordinates: x y z.";
        return false;
    }
    double values[3]{};
    for (size_t i = 0; i < 3; ++i) {
        const auto &token = arguments[i + 1];
        if (token.find('~') != std::string::npos) {
            error = "Relative coordinates are not supported; use absolute feet coordinates.";
            return false;
        }
        if (token.empty() || token.find_first_not_of("0123456789+-.eE") != std::string::npos) {
            error = "Invalid coordinate '" + token + "'; expected a finite decimal number.";
            return false;
        }
        std::istringstream stream(token);
        stream.imbue(std::locale::classic());
        stream >> std::noskipws >> values[i];
        if (!stream || !stream.eof() || !std::isfinite(values[i])) {
            error = "Invalid coordinate '" + token + "'; expected a finite number.";
            return false;
        }
        if (values[i] < std::numeric_limits<int>::min() ||
            values[i] > std::numeric_limits<int>::max() ||
            (i != 1 && std::abs(values[i]) > 30000000.0)) {
            error = "Coordinate is outside the supported world range.";
            return false;
        }
        if (blocks && std::floor(values[i]) != values[i]) {
            error = "Mine block coordinates must be whole numbers.";
            return false;
        }
    }
    position = {values[0], values[1], values[2]};
    return true;
}

bool blockIdentifier(std::string &identifier) {
    std::transform(identifier.begin(), identifier.end(), identifier.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto colon = identifier.find(':');
    if (colon == std::string::npos) identifier = "minecraft:" + identifier;
    const auto separator = identifier.find(':');
    if (separator == 0 || separator + 1 == identifier.size() ||
        identifier.find(':', separator + 1) != std::string::npos) return false;
    bool hasLetter = false;
    for (size_t i = 0; i < identifier.size(); ++i) {
        const char c = identifier[i];
        if (i == separator) continue;
        if (c >= 'a' && c <= 'z') hasLetter = i > separator || hasLetter;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
            c == '-' || c == '.' || (i > separator && c == '/')) continue;
        return false;
    }
    return hasLetter;
}

}

std::string pathfindModeName(PathfindMode mode) {
    switch (mode) {
    case PathfindMode::GoTo: return "GoTo";
    case PathfindMode::Follow: return "Follow";
    case PathfindMode::Mine: return "Mine";
    case PathfindMode::Explore: return "Explore";
    case PathfindMode::Patrol: return "Patrol";
    case PathfindMode::Chop: return "Chop";
    }
    return "Unknown";
}

std::optional<PathfindCommand> parsePathfindCommand(const std::vector<std::string> &arguments,
                                                  std::string &error) {
    error.clear();
    const std::string help = "Usage: pathfind goto x y z | waypoint <name> | follow <name|nearest> | "
                             "mine <x y z|block> | chop | explore <x y z|north|south|east|west> | "
                             "patrol <name, name, ...> | pause | resume | stop | status";
    if (arguments.empty()) {
        error = help;
        return std::nullopt;
    }
    PathfindCommand command;
    const auto &verb = arguments.front();
    const std::pair<const char *, PathfindCommandKind> controls[] = {
        {"pause", PathfindCommandKind::Pause}, {"resume", PathfindCommandKind::Resume},
        {"stop", PathfindCommandKind::Stop}, {"status", PathfindCommandKind::Status}
    };
    for (const auto &control : controls) {
        if (verb != control.first) continue;
        if (arguments.size() != 1) {
            error = verb + " does not accept arguments.";
            return std::nullopt;
        }
        command.kind = control.second;
        return command;
    }
    auto &request = command.request;
    if (verb == "goto" || (verb == "mine" && arguments.size() != 2) ||
        (verb == "explore" && arguments.size() != 2)) {
        request.mode = verb == "mine" ? PathfindMode::Mine :
                       verb == "explore" ? PathfindMode::Explore : PathfindMode::GoTo;
        if (!coordinates(arguments, request.destination, request.mode == PathfindMode::Mine, error))
            return std::nullopt;
        request.hasCoordinates = true;
        if (request.mode == PathfindMode::Mine) {
            request.block = {static_cast<int>(request.destination.x), static_cast<int>(request.destination.y),
                             static_cast<int>(request.destination.z)};
        }
    } else if (verb == "waypoint" || verb == "follow") {
        request.mode = verb == "follow" ? PathfindMode::Follow : PathfindMode::GoTo;
        request.target = joined(arguments, 1);
        if (request.target.empty()) {
            error = verb + " requires a name.";
            return std::nullopt;
        }
    } else if (verb == "mine") {
        request.mode = PathfindMode::Mine;
        request.target = arguments[1];
        if (!blockIdentifier(request.target)) {
            error = "Invalid block identifier; use a name such as minecraft:stone.";
            return std::nullopt;
        }
    } else if (verb == "explore") {
        request.mode = PathfindMode::Explore;
        request.target = arguments[1];
        if (request.target != "north" && request.target != "south" &&
            request.target != "east" && request.target != "west") {
            error = "Explore requires north, south, east, west, or three coordinates.";
            return std::nullopt;
        }
    } else if (verb == "chop") {
        if (arguments.size() != 1) {
            error = "chop does not accept arguments.";
            return std::nullopt;
        }
        request.mode = PathfindMode::Chop;
    } else if (verb == "patrol") {
        request.mode = PathfindMode::Patrol;
        const auto names = joined(arguments, 1);
        size_t first = 0;
        do {
            const auto comma = names.find(',', first);
            const auto name = trim(names.substr(first, comma == std::string::npos ? comma : comma - first));
            if (name.empty()) {
                error = "Patrol requires a comma-separated list of nonempty waypoint names.";
                return std::nullopt;
            }
            request.waypoints.push_back(name);
            if (comma == std::string::npos) break;
            first = comma + 1;
        } while (true);
    } else {
        error = "Unknown pathfind command '" + verb + "'. " + help;
        return std::nullopt;
    }
    return command;
}

}
