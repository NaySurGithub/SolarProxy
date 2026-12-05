#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace solar::desktop {

struct ServerHistory {
    std::string lastServer;
    std::vector<std::string> recentServers;
    std::string deviceId;
    std::string deviceProfile;
    std::map<std::string, std::string> spoofDeviceIds;

    static std::filesystem::path defaultPath();
    static ServerHistory load(const std::filesystem::path &path);
    void save(const std::filesystem::path &path) const;
    void rememberServer(const std::string &address);
};

}
