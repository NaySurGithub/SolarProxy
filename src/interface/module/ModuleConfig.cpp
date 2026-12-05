#include "solar/interface/module/ModuleConfig.h"

#include "solar/core/JsonWriter.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

constexpr int kFormatVersion = 2;
constexpr size_t kMaximumPrefixLength = 3;

std::string serverKey(const std::string &server) {
    std::string key = server;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return key;
}

}

ModuleConfig::ModuleConfig(std::filesystem::path file) : file_(std::move(file)) {
    load();
}

std::vector<std::string> ModuleConfig::settingOptions(const std::string &moduleId, const std::string &key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto module = settingOptions_.find(moduleId);
    if (module == settingOptions_.end()) {
        return {};
    }
    const auto found = module->second.find(key);
    return found == module->second.end() ? std::vector<std::string>() : found->second;
}

void ModuleConfig::setSettingOptions(const std::string &moduleId, const std::string &key,
                                     std::vector<std::string> options) {
    std::lock_guard<std::mutex> lock(mutex_);
    settingOptions_[moduleId][key] = std::move(options);
}

void ModuleConfig::load() {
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
    if (const auto *language = root->get("language");
        language != nullptr && language->isString() && !language->mString.empty()) {
        language_ = language->mString;
    }
    if (const auto *prefix = root->get("prefix"); prefix != nullptr && prefix->isString() && !prefix->mString.empty()) {
        commandPrefix_ = prefix->mString;
    }
    if (const auto *servers = root->get("visuals_off"); servers != nullptr && servers->isArray()) {
        for (const auto &server : servers->mArray) {
            if (server->isString() && !server->mString.empty()) {
                visualsDisabled_.insert(serverKey(server->mString));
            }
        }
    }
    if (const auto *enabled = root->get("enabled"); enabled != nullptr && enabled->isObject()) {
        for (const auto &id : enabled->mKeys) {
            enabled_[id] = enabled->get(id)->boolean(false);
        }
    }
    const auto *settings = root->get("settings");
    if (settings == nullptr || !settings->isObject()) {
        return;
    }
    for (const auto &id : settings->mKeys) {
        const auto *values = settings->get(id);
        if (values == nullptr || !values->isObject()) {
            continue;
        }
        for (const auto &key : values->mKeys) {
            settings_[id][key] = json_writer::write(*values->get(key));
        }
    }
    if (auto hitbox = settings_.find("hit_box"); hitbox != settings_.end()) {
        auto &values = hitbox->second;
        if (const auto width = values.find("width"); width != values.end()) {
            values.try_emplace("x", width->second);
            values.try_emplace("z", width->second);
        }
        if (const auto height = values.find("height"); height != values.end()) {
            values.try_emplace("y", height->second);
        }
        values.erase("width");
        values.erase("height");
    }
}

void ModuleConfig::save() const {
    if (file_.empty()) {
        return;
    }
    json_writer::Object enabled;
    for (const auto &[id, state] : enabled_) {
        enabled.boolean(id, state);
    }
    json_writer::Object settings;
    for (const auto &[id, values] : settings_) {
        json_writer::Object module;
        for (const auto &[key, value] : values) {
            module.raw(key, value);
        }
        settings.raw(id, module.str());
    }
    const auto document =
        json_writer::Object()
            .number("version", kFormatVersion)
            .string("prefix", commandPrefix_)
            .string("language", language_)
            .raw("visuals_off", json_writer::stringArray({visualsDisabled_.begin(), visualsDisabled_.end()}))
            .raw("enabled", enabled.str())
            .raw("settings", settings.str())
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

uint64_t ModuleConfig::revision() const {
    return revision_.load();
}

std::optional<bool> ModuleConfig::enabled(const std::string &moduleId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = enabled_.find(moduleId);
    if (found == enabled_.end()) {
        return std::nullopt;
    }
    return found->second;
}

void ModuleConfig::setEnabled(const std::string &moduleId, bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    enabled_[moduleId] = enabled;
    revision_.fetch_add(1);
    save();
}

std::optional<std::string> ModuleConfig::setting(const std::string &moduleId, const std::string &key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto module = settings_.find(moduleId);
    if (module == settings_.end()) {
        return std::nullopt;
    }
    const auto value = module->second.find(key);
    if (value == module->second.end()) {
        return std::nullopt;
    }
    return value->second;
}

void ModuleConfig::setSetting(const std::string &moduleId, const std::string &key, const std::string &valueJson) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_[moduleId][key] = valueJson;
    revision_.fetch_add(1);
    save();
}

std::string ModuleConfig::commandPrefix() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return commandPrefix_;
}

void ModuleConfig::setCommandPrefix(const std::string &prefix) {
    if (prefix.empty() || prefix.size() > kMaximumPrefixLength || prefix.find(' ') != std::string::npos) {
        throw std::invalid_argument("The prefix must be 1 to 3 characters without spaces");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    commandPrefix_ = prefix;
    revision_.fetch_add(1);
    save();
}

std::string ModuleConfig::language() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return language_;
}

void ModuleConfig::setLanguage(const std::string &language) {
    std::lock_guard<std::mutex> lock(mutex_);
    language_ = language.empty() ? "auto" : language;
    revision_.fetch_add(1);
    save();
}

bool ModuleConfig::visualsDisabled(const std::string &server) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return visualsDisabled_.count(serverKey(server)) != 0;
}

void ModuleConfig::setVisualsDisabled(const std::string &server, bool disabled) {
    if (server.empty()) {
        throw std::invalid_argument("The server address is unknown");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (disabled) {
        visualsDisabled_.insert(serverKey(server));
    } else {
        visualsDisabled_.erase(serverKey(server));
    }
    revision_.fetch_add(1);
    save();
}

}
