#pragma once

#include "solar/desktop/servers/ServerHistory.h"
#include "solar/network/net/TargetResolver.h"

#include <optional>
#include <string>

namespace solar::desktop {

struct ConnectionSelection {
    ResolvedTarget target;
    bool rememberServer = false;
};

std::optional<ConnectionSelection> chooseConnection(const ServerHistory &history,
    MinecraftAuthentication &authentication, const std::atomic<bool> &cancel);

std::optional<std::string> normalizeServerAddress(const std::string &address);
std::optional<std::string> chooseMotd(const std::string &defaultMotd);
std::optional<std::string> chooseServer(const ServerHistory &history);

}
