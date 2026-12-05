#pragma once

#include "solar/game/world/Entity.h"

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace solar {

class FriendList {
public:
    explicit FriendList(std::filesystem::path file = {});

    bool contains(const std::string &name) const;
    bool contains(const Entity &entity) const;
    bool add(const std::string &name);
    bool remove(const std::string &name);
    std::vector<std::string> names() const;

private:
    void load();
    void save() const;

    std::filesystem::path file_;
    mutable std::mutex mutex_;
    std::vector<std::string> names_;
};

}
