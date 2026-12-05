#include "solar/desktop/servers/ServerHistory.h"
#include "solar/desktop/platform/Paths.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace solar::desktop {
namespace {

constexpr size_t kMaximumRecentServers = 10;

std::string quote(const std::string &value) {
    std::string result = "\"";
    for (const char character : value) {
        switch (character) {
        case '"':
            result += "\\\"";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\r':
            result += "\\r";
            break;
        case '\t':
            result += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(character) < 0x20) {
                char escaped[8];
                std::snprintf(escaped, sizeof(escaped), "\\u%04x", character);
                result += escaped;
            } else {
                result += character;
            }
        }
    }
    return result + "\"";
}

bool equalsIgnoreCase(const std::string &left, const std::string &right) {
    return left.size() == right.size() &&
           std::equal(left.begin(), left.end(), right.begin(), [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
           });
}

std::string readFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

}

std::filesystem::path ServerHistory::defaultPath() {
    return executableDirectory() / "server.json";
}

ServerHistory ServerHistory::load(const std::filesystem::path &path) {
    ServerHistory history;
    if (!std::filesystem::exists(path)) {
        return history;
    }
    const auto root = json::parse(readFile(path));
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Invalid server history file: " + path.string());
    }
    if (const auto *value = root->get("last_server")) {
        history.lastServer = value->string();
    }
    if (const auto *value = root->get("device_id")) {
        history.deviceId = value->string();
    }
    if (const auto *value = root->get("device_profile")) {
        history.deviceProfile = value->string();
    }
    if (const auto *servers = root->get("recent_servers"); servers != nullptr && servers->isArray()) {
        for (const auto &server : servers->mArray) {
            if (server->isString()) {
                history.recentServers.push_back(server->mString);
            }
        }
    }
    if (const auto *ids = root->get("spoof_device_ids"); ids != nullptr && ids->isObject()) {
        for (const auto &key : ids->mKeys) {
            history.spoofDeviceIds[key] = ids->get(key)->string();
        }
    }
    return history;
}

void ServerHistory::save(const std::filesystem::path &path) const {
    std::ostringstream output;
    output << "{\n  \"last_server\": " << quote(lastServer) << ",\n  \"recent_servers\": [";
    for (size_t index = 0; index < recentServers.size(); ++index) {
        output << (index == 0 ? "\n    " : ",\n    ") << quote(recentServers[index]);
    }
    output << (recentServers.empty() ? "]" : "\n  ]");
    if (!deviceId.empty()) {
        output << ",\n  \"device_id\": " << quote(deviceId);
    }
    if (!deviceProfile.empty()) {
        output << ",\n  \"device_profile\": " << quote(deviceProfile);
    }
    if (!spoofDeviceIds.empty()) {
        output << ",\n  \"spoof_device_ids\": {";
        bool first = true;
        for (const auto &[profile, id] : spoofDeviceIds) {
            output << (first ? "\n    " : ",\n    ") << quote(profile) << ": " << quote(id);
            first = false;
        }
        output << "\n  }";
    }
    output << "\n}\n";

    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << output.str();
        if (!file) {
            throw std::runtime_error("Could not write " + temporary.string());
        }
    }
    std::filesystem::rename(temporary, path);
}

void ServerHistory::rememberServer(const std::string &address) {
    if (address.empty()) {
        return;
    }
    std::vector<std::string> recent{address};
    for (const auto &existing : recentServers) {
        if (recent.size() == kMaximumRecentServers) {
            break;
        }
        if (!equalsIgnoreCase(existing, address)) {
            recent.push_back(existing);
        }
    }
    lastServer = address;
    recentServers = std::move(recent);
}

}
