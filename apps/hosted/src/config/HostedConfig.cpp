#include "solar/hosted/config/HostedConfig.h"

#include "solar/core/ChatStyle.h"
#include "solar/network/net/Target.h"

#include "Core/Json/Json.h"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace solar::hosted {
namespace {

constexpr size_t kMinimumSecretLength = 32;

std::string trimmed(const std::string &value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

std::string environment(const char *name) {
    const char *value = std::getenv(name);
    return value == nullptr ? std::string() : trimmed(value);
}

void readString(const json::Value &object, const char *key, std::string &target) {
    if (const auto *value = object.get(key); value != nullptr && value->isString()) {
        target = value->mString;
    }
}

void readPath(const json::Value &object, const char *key, std::filesystem::path &target) {
    if (const auto *value = object.get(key); value != nullptr && value->isString()) {
        target = value->mString;
    }
}

void readFile(const std::filesystem::path &path, HostedConfig &config) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return;
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    const auto root = json::parse(contents.str());
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Invalid hosted configuration: " + path.string());
    }
    readString(*root, "listen_address", config.listenAddress);
    readString(*root, "public_address", config.publicAddress);
    readString(*root, "server_name", config.serverName);
    readString(*root, "server_sub_name", config.serverSubName);
    readString(*root, "session_secret", config.sessionSecret);
    readString(*root, "color", config.color);
    readString(*root, "website_url", config.websiteUrl);
    readPath(*root, "data_directory", config.dataDirectory);
    readPath(*root, "pack_path", config.packPath);
    if (const auto *value = root->get("maximum_players"); value != nullptr && value->isNumber()) {
        config.maximumPlayers = value->integer();
    }
    if (const auto *value = root->get("logs")) {
        config.logs = value->boolean(config.logs);
    }
    if (const auto *database = root->get("database"); database != nullptr && database->isObject()) {
        readString(*database, "host", config.database.host);
        readString(*database, "name", config.database.name);
        readString(*database, "username", config.database.username);
        readString(*database, "password", config.database.password);
        if (const auto *port = database->get("port"); port != nullptr && port->isNumber()) {
            config.database.port = static_cast<uint16_t>(port->integer());
        }
    }
}

void overrideString(const char *name, std::string &target) {
    if (const auto value = environment(name); !value.empty()) {
        target = value;
    }
}

void overridePath(const char *name, std::filesystem::path &target) {
    if (const auto value = environment(name); !value.empty()) {
        target = value;
    }
}

void applyEnvironment(HostedConfig &config) {
    overrideString("SOLAR_LISTEN_ADDRESS", config.listenAddress);
    overrideString("SOLAR_PUBLIC_ADDRESS", config.publicAddress);
    overrideString("SOLAR_SERVER_NAME", config.serverName);
    overrideString("SOLAR_SERVER_SUB_NAME", config.serverSubName);
    overridePath("SOLAR_DATA_DIRECTORY", config.dataDirectory);
    overridePath("SOLAR_PACK_PATH", config.packPath);
    overrideString("SOLAR_SESSION_SECRET", config.sessionSecret);
    overrideString("SOLAR_COLOR", config.color);
    overrideString("SOLAR_WEBSITE_URL", config.websiteUrl);
    overrideString("SOLAR_DB_HOST", config.database.host);
    overrideString("SOLAR_DB_NAME", config.database.name);
    overrideString("SOLAR_DB_USER", config.database.username);
    overrideString("SOLAR_DB_PASSWORD", config.database.password);
    if (const auto value = environment("SOLAR_LOGS"); !value.empty()) {
        config.logs = value == "1" || value == "true" || value == "TRUE" || value == "True";
    }
    if (const auto value = environment("SOLAR_DB_PORT"); !value.empty()) {
        config.database.port = static_cast<uint16_t>(std::strtoul(value.c_str(), nullptr, 10));
    }
    if (const auto value = environment("SOLAR_MAX_PLAYERS"); !value.empty()) {
        config.maximumPlayers = std::atoi(value.c_str());
    }
}

void resolvePaths(HostedConfig &config, const std::filesystem::path &configPath) {
    const auto base = std::filesystem::absolute(configPath).parent_path();
    if (config.dataDirectory.is_relative()) {
        config.dataDirectory = base / config.dataDirectory;
    }
    if (config.packPath.is_relative()) {
        config.packPath = base / config.packPath;
    }
}

}

HostedConfig HostedConfig::load(const std::filesystem::path &path) {
    HostedConfig config;
    readFile(path, config);
    applyEnvironment(config);
    resolvePaths(config, path);
    config.validate();
    return config;
}

void HostedConfig::validate() const {
    Target::parse(listenAddress, Transport::RakNet);
    Target::parse(publicAddress, Transport::RakNet);
    if (serverName.empty()) {
        throw std::invalid_argument("server_name cannot be empty");
    }
    if (!chat::colorCodeForName(color)) {
        throw std::invalid_argument("unsupported color \"" + color + "\"");
    }
    if (maximumPlayers < 1) {
        throw std::invalid_argument("maximum_players must be positive");
    }
    if (sessionSecret.size() < kMinimumSecretLength) {
        throw std::invalid_argument("session_secret must be the same 32+ character SESSION_SECRET used by the website");
    }
    if (websiteUrl.rfind("https://", 0) != 0 && websiteUrl.rfind("http://", 0) != 0) {
        throw std::invalid_argument("website_url must be an absolute HTTP or HTTPS URL");
    }
    if (database.host.empty() || database.name.empty() || database.username.empty() || database.password.empty() ||
        database.port == 0) {
        throw std::invalid_argument("database connection is incomplete");
    }
}

}
