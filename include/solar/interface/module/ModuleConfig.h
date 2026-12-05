#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace solar {

class ModuleConfig {
public:
    explicit ModuleConfig(std::filesystem::path file = {});

    uint64_t revision() const;

    std::optional<bool> enabled(const std::string &moduleId) const;
    void setEnabled(const std::string &moduleId, bool enabled);

    std::optional<std::string> setting(const std::string &moduleId, const std::string &key) const;
    void setSetting(const std::string &moduleId, const std::string &key, const std::string &valueJson);
    std::vector<std::string> settingOptions(const std::string &moduleId, const std::string &key) const;
    void setSettingOptions(const std::string &moduleId, const std::string &key, std::vector<std::string> options);

    std::string commandPrefix() const;
    std::string language() const;
    void setLanguage(const std::string &language);
    void setCommandPrefix(const std::string &prefix);

    bool visualsDisabled(const std::string &server) const;
    void setVisualsDisabled(const std::string &server, bool disabled);

private:
    void load();
    void save() const;

    std::filesystem::path file_;
    mutable std::mutex mutex_;
    std::atomic<uint64_t> revision_{0};
    std::map<std::string, bool> enabled_;
    std::map<std::string, std::map<std::string, std::string>> settings_;
    std::map<std::string, std::map<std::string, std::vector<std::string>>> settingOptions_;
    std::string commandPrefix_ = ".";
    std::string language_ = "auto";
    std::set<std::string> visualsDisabled_;
};

}
