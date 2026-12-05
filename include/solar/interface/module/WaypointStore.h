#pragma once

#include "solar/game/world/Coordinates.h"

#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace solar {

struct Waypoint {
    std::string name;
    std::string server;
    int dimension = 0;
    Position position;
};

class WaypointStore {
public:
    explicit WaypointStore(std::filesystem::path file = {});

    bool add(const Waypoint &waypoint);
    bool remove(const std::string &server, int dimension, const std::string &name);
    size_t clear(const std::string &server);
    std::vector<Waypoint> entries() const;

private:
    void load();
    void save() const;

    std::filesystem::path file_;
    mutable std::mutex mutex_;
    std::vector<Waypoint> entries_;
};

}
