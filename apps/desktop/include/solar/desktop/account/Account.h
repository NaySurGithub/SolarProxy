#pragma once

#include "solar/core/Logger.h"

#include "Network/Auth/MinecraftAuthentication.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace solar::desktop {

struct Account {
    std::unique_ptr<MinecraftAuthentication> authentication;
    std::string xuid;
    std::string gamertag;
};

Account signIn(const std::filesystem::path &cacheFile, const std::atomic<bool> &cancel, const Logger &logger);

}
