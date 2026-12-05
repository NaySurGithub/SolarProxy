#pragma once

#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace solar::mobile {

struct SettingsData {
    std::vector<std::string> customServers;
    std::vector<std::string> recentServers;
    std::vector<std::string> resourcePackPaths;
    std::string skinData;
    std::string capeData;
    std::string geometryData;
    std::string skinGeometryVersion = "0.0.0";
    std::string skinArmSize;
    std::string deviceProfile;
};

class AppSettings {
public:
    explicit AppSettings(std::filesystem::path path);

    SettingsData snapshot();
    void update(const std::function<void(SettingsData &)> &change);

private:
    void load();
    std::string serialize(const SettingsData &data) const;

    std::filesystem::path path_;
    std::mutex mutex_;
    SettingsData data_;
};

}
