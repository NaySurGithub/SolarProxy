#pragma once

#include "solar/network/net/TargetResolver.h"

#include <atomic>
#include <string>

namespace solar::hosted {

ResolvedTarget resolveTarget(const std::string &target, MinecraftAuthentication &authentication,
                             const ClientVersion &client, const std::atomic<bool> *cancel);

}
