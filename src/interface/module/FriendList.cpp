#include "solar/interface/module/FriendList.h"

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

std::string trim(const std::string &value) {
    const auto first = value.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    return value.substr(first, value.find_last_not_of(" \t") - first + 1);
}

std::string normalise(const std::string &name) {
    auto value = trim(name);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

}

FriendList::FriendList(std::filesystem::path file) : file_(std::move(file)) {
    load();
}

void FriendList::load() {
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
    const auto *friends = root->get("friends");
    if (friends == nullptr || !friends->isArray()) {
        return;
    }
    std::vector<std::string> seen;
    for (const auto &entry : friends->mArray) {
        const auto name = trim(entry->string());
        const auto key = normalise(name);
        if (key.empty() || std::find(seen.begin(), seen.end(), key) != seen.end()) {
            continue;
        }
        seen.push_back(key);
        names_.push_back(name);
    }
}

void FriendList::save() const {
    if (file_.empty()) {
        return;
    }
    const auto document = json_writer::Object()
                              .number("version", kFormatVersion)
                              .raw("friends", json_writer::stringArray(names_))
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

bool FriendList::contains(const std::string &name) const {
    const auto key = normalise(name);
    if (key.empty()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return std::any_of(names_.begin(), names_.end(), [&key](const std::string &entry) {
        return normalise(entry) == key;
    });
}

bool FriendList::contains(const Entity &entity) const {
    return entity.isPlayer() && (contains(entity.name) || contains(entity.nameTag));
}

bool FriendList::add(const std::string &name) {
    const auto value = trim(name);
    const auto key = normalise(value);
    if (key.empty()) {
        throw std::invalid_argument("Friend name cannot be empty");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto &entry : names_) {
        if (normalise(entry) == key) {
            return false;
        }
    }
    names_.push_back(value);
    save();
    return true;
}

bool FriendList::remove(const std::string &name) {
    const auto key = normalise(name);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = std::find_if(names_.begin(), names_.end(), [&key](const std::string &entry) {
        return normalise(entry) == key;
    });
    if (found == names_.end()) {
        return false;
    }
    names_.erase(found);
    save();
    return true;
}

std::vector<std::string> FriendList::names() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return names_;
}

}
