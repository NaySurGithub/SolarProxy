#include "solar/hosted/account/HostedAccount.h"

#include "Core/Json/Json.h"
#include "Network/Auth/XboxLiveConfig.h"
#include "Protocol/ProtocolInfo.h"

#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace solar::hosted {
namespace {

std::string cachedRefreshToken(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream contents;
    contents << file.rdbuf();
    const auto root = json::parse(contents.str());
    const auto *token = root == nullptr ? nullptr : root->get("refresh_token");
    return token == nullptr ? std::string() : token->string();
}

void writeSeed(const std::filesystem::path &path, const std::string &refreshToken) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << "{\"access_token\":\"\",\"refresh_token\":\"" << json::escape(refreshToken)
         << "\",\"token_type\":\"bearer\",\"expiry\":0}";
    if (!file) {
        throw std::runtime_error("Could not prepare the Microsoft account cache");
    }
}

}

HostedAccount::HostedAccount(const std::filesystem::path &directory, const std::string &sessionKey,
                             const std::string &refreshToken, RotationHandler onRotation)
    : cacheFile_(directory / ("account-" + sessionKey + ".json")),
      refreshToken_(refreshToken),
      onRotation_(std::move(onRotation)) {
    std::filesystem::create_directories(directory);
    writeSeed(cacheFile_, refreshToken_);
    authentication_ = std::make_unique<MinecraftAuthentication>(XboxLiveConfig::android(), cacheFile_.string(),
                                                                ProtocolInfo::MINECRAFT_VERSION_NETWORK);
    auto &live = authentication_->getLiveAuthentication();
    live.setCancelFlag(&deviceCodeAborted_);
    live.setDeviceCodeCallback([this](const std::string &, const std::string &) {
        deviceCodeAborted_.store(true);
    });
}

HostedAccount::~HostedAccount() {
    try {
        persistRotation();
    } catch (const std::exception &) {
    }
    std::error_code ignored;
    std::filesystem::remove(cacheFile_, ignored);
}

MinecraftAuthentication &HostedAccount::authentication() {
    return *authentication_;
}

void HostedAccount::persistRotation() {
    const auto current = cachedRefreshToken(cacheFile_);
    if (current.empty() || current == refreshToken_) {
        return;
    }
    refreshToken_ = current;
    if (onRotation_) {
        onRotation_(current);
    }
}

}
