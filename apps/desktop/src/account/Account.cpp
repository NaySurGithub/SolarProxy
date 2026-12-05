#include "solar/desktop/account/Account.h"
#include "solar/desktop/cli/Console.h"

#include "Network/Auth/XboxLiveConfig.h"
#include "Protocol/ProtocolInfo.h"

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace solar::desktop {
namespace {

constexpr std::string_view kLogCategory = "account";
const std::string kXboxRelyingParty = "http://xboxlive.com";

}

Account signIn(const std::filesystem::path &cacheFile, const std::atomic<bool> &cancel, const Logger &logger) {
    Account account;
    account.authentication = std::make_unique<MinecraftAuthentication>(
        XboxLiveConfig::android(), cacheFile.string(), ProtocolInfo::MINECRAFT_VERSION_NETWORK);
    auto &live = account.authentication->getLiveAuthentication();
    live.setCancelFlag(&cancel);
    live.setDeviceCodeCallback([](const std::string &url, const std::string &code) {
        console::printHeading("Sign in with your Microsoft account:");
        std::cout << "   Open " << console::kAccent << url << console::kReset << " and enter the code "
                  << console::kAccent << code << console::kReset << "\n\n"
                  << std::flush;
    });

    LiveToken liveToken;
    std::string error;
    if (!live.getToken(liveToken, error)) {
        throw std::runtime_error("Microsoft sign-in failed: " + error);
    }
    logger.info(kLogCategory, "Microsoft authentication ready");

    XboxLiveToken xboxToken;
    if (account.authentication->getXboxLiveAuthentication().requestToken(kXboxRelyingParty, xboxToken, error)) {
        account.xuid = xboxToken.mXuid;
        account.gamertag = xboxToken.mGamerTag;
    } else {
        logger.warning(kLogCategory, "Could not resolve the Xbox identity: " + error);
    }
    return account;
}

}
