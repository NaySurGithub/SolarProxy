#pragma once

#include "Network/Auth/MinecraftAuthentication.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace solar::hosted {

class HostedAccount {
public:
    using RotationHandler = std::function<void(const std::string &refreshToken)>;

    HostedAccount(const std::filesystem::path &directory, const std::string &sessionKey,
                  const std::string &refreshToken, RotationHandler onRotation);
    ~HostedAccount();

    HostedAccount(const HostedAccount &) = delete;
    HostedAccount &operator=(const HostedAccount &) = delete;

    MinecraftAuthentication &authentication();
    void persistRotation();

private:
    std::filesystem::path cacheFile_;
    std::string refreshToken_;
    RotationHandler onRotation_;
    std::atomic<bool> deviceCodeAborted_{false};
    std::unique_ptr<MinecraftAuthentication> authentication_;
};

}
