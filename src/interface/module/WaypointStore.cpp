#include "solar/interface/module/WaypointStore.h"

#include "solar/core/JsonWriter.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace solar {
namespace {

constexpr int kFormatVersion = 1;

bool sameName(const std::string &left, const std::string &right) {
    return left.size() == right.size() &&
           std::equal(left.begin(), left.end(), right.begin(), [](unsigned char first, unsigned char second) {
               return std::tolower(first) == std::tolower(second);
           });
}

}

WaypointStore::WaypointStore(std::filesystem::path file) : file_(std::move(file)) {
    load();
}

void WaypointStore::load() {
    if (file_.empty()) {
        return;
    }
    std::ifstream stream(file_, std::ios::binary);
    if (!stream) {
        return;
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    const auto root = json::parse(contents.str());
    if (root == nullptr || !root->isObject()) {
        return;
    }
    const auto *waypoints = root->get("waypoints");
    if (waypoints == nullptr || !waypoints->isArray()) {
        return;
    }
    for (const auto &entry : waypoints->mArray) {
        if (entry == nullptr || !entry->isObject()) {
            continue;
        }
        const auto *name = entry->get("name");
        const auto *server = entry->get("server");
        const auto *dimension = entry->get("dimension");
        const auto *position = entry->get("position");
        if (name == nullptr || name->string().empty()) {
            continue;
        }
        Waypoint waypoint;
        waypoint.name = name->string();
        waypoint.server = server == nullptr ? std::string() : server->string();
        waypoint.dimension = dimension != nullptr && dimension->isNumber() ? static_cast<int>(dimension->mNumber) : 0;
        if (position != nullptr && position->isArray() && position->mArray.size() == 3) {
            waypoint.position = {position->mArray[0]->mNumber, position->mArray[1]->mNumber,
                                 position->mArray[2]->mNumber};
        }
        entries_.push_back(std::move(waypoint));
    }
}

void WaypointStore::save() const {
    if (file_.empty()) {
        return;
    }
    std::string waypoints;
    for (const auto &entry : entries_) {
        const auto position = "[" + json_writer::number(entry.position.x) + "," +
                              json_writer::number(entry.position.y) + "," + json_writer::number(entry.position.z) +
                              "]";
        const auto encoded = json_writer::Object()
                                 .string("name", entry.name)
                                 .string("server", entry.server)
                                 .number("dimension", entry.dimension)
                                 .raw("position", position)
                                 .str();
        waypoints += (waypoints.empty() ? "" : ",") + encoded;
    }
    const auto document = json_writer::Object()
                              .number("version", kFormatVersion)
                              .raw("waypoints", "[" + waypoints + "]")
                              .str();
    std::filesystem::create_directories(file_.parent_path());
    auto temporary = file_;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream << document;
        if (!stream) {
            throw std::runtime_error("Could not save " + file_.string());
        }
    }
    std::filesystem::rename(temporary, file_);
}

bool WaypointStore::add(const Waypoint &waypoint) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto &entry : entries_) {
        if (entry.server == waypoint.server && entry.dimension == waypoint.dimension &&
            sameName(entry.name, waypoint.name)) {
            return false;
        }
    }
    entries_.push_back(waypoint);
    save();
    return true;
}

bool WaypointStore::remove(const std::string &server, int dimension, const std::string &name) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = std::find_if(entries_.begin(), entries_.end(), [&](const Waypoint &entry) {
        return entry.server == server && entry.dimension == dimension && sameName(entry.name, name);
    });
    if (found == entries_.end()) {
        return false;
    }
    entries_.erase(found);
    save();
    return true;
}

size_t WaypointStore::clear(const std::string &server) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto before = entries_.size();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&server](const Waypoint &entry) {
                                      return entry.server == server;
                                  }),
                   entries_.end());
    const auto cleared = before - entries_.size();
    if (cleared > 0) {
        save();
    }
    return cleared;
}

std::vector<Waypoint> WaypointStore::entries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_;
}

}
