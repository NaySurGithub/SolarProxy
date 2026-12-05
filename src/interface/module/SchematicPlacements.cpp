#include "solar/interface/module/SchematicPlacements.h"

#include "solar/core/JsonWriter.h"

#include "Core/Json/Json.h"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace solar {

SchematicPlacements::SchematicPlacements(std::filesystem::path file) : file_(std::move(file)) {
}

std::map<std::string, StoredSchematicPlacement> SchematicPlacements::load() const {
    std::map<std::string, StoredSchematicPlacement> stored;
    if (file_.empty()) {
        return stored;
    }
    std::ifstream stream(file_, std::ios::binary);
    if (!stream) {
        return stored;
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    const auto root = json::parse(contents.str());
    if (root == nullptr || !root->isObject()) {
        return stored;
    }
    for (const auto &[scope, value] : root->mObject) {
        if (value == nullptr || !value->isObject()) {
            continue;
        }
        StoredSchematicPlacement placement;
        if (const auto *origin = value->get("origin"); origin != nullptr && origin->isArray() &&
                                                         origin->mArray.size() == 3) {
            for (size_t axis = 0; axis < 3; ++axis) {
                placement.origin[axis] = static_cast<int32_t>(origin->mArray[axis]->mNumber);
            }
        }
        if (const auto *rotation = value->get("rotation")) {
            placement.rotation = static_cast<uint8_t>(rotation->mNumber);
        }
        if (const auto *anchor = value->get("anchor")) {
            placement.anchor = static_cast<uint8_t>(anchor->mNumber);
        }
        if (const auto *dimension = value->get("dimension")) {
            placement.dimension = static_cast<int32_t>(dimension->mNumber);
        }
        stored.emplace(scope, placement);
    }
    return stored;
}

std::optional<StoredSchematicPlacement> SchematicPlacements::find(const std::string &scope) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto stored = load();
    const auto found = stored.find(scope);
    if (found == stored.end()) {
        return std::nullopt;
    }
    return found->second;
}

void SchematicPlacements::store(const std::string &scope, const StoredSchematicPlacement &placement) {
    if (file_.empty() || scope.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto stored = load();
    stored[scope] = placement;
    json_writer::Object document;
    for (const auto &[key, entry] : stored) {
        const auto origin = "[" + json_writer::number(entry.origin[0]) + "," + json_writer::number(entry.origin[1]) +
                            "," + json_writer::number(entry.origin[2]) + "]";
        document.raw(key, json_writer::Object()
                              .raw("origin", origin)
                              .number("rotation", entry.rotation)
                              .number("anchor", entry.anchor)
                              .number("dimension", entry.dimension)
                              .str());
    }
    std::filesystem::create_directories(file_.parent_path());
    auto temporary = file_;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream << document.str();
        if (!stream) {
            throw std::runtime_error("Could not save " + file_.string());
        }
    }
    std::filesystem::rename(temporary, file_);
}

}
