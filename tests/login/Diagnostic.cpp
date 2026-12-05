#include "solar/network/login/ClientData.h"
#include "Core/Json/Json.h"
#include "Network/Crypto/Base64.h"
#include "solar/network/login/DeviceSpoofer.h"
#include <iostream>
#include <stdexcept>
int main() {
    const auto output = solar::clientDataDiagnostic(R"({"GameVersion":"1.26.52","DeviceModel":"Phone\nmodel","DeviceOS":1,"TrustedSkin":false,"PlatformOnlineId":"PRIVATE_XUID","DeviceId":"PRIVATE_DEVICE","ClientRandomId":9223372036854775807,"SkinData":"PRIVATE_SKIN","PlatformUserId":"","Token":"PRIVATE_TOKEN","identityPublicKey":"PRIVATE_KEY","FutureField":"PRIVATE_FUTURE"})");
    const auto object = json::parse(output);
    if (!object || !object->isObject() || output.find("PRIVATE_") != std::string::npos ||
        !object->get("TrustedSkin") || object->get("TrustedSkin")->boolean(true) ||
        !object->get("PlatformOnlineIdPresent")->boolean() ||
        object->get("PlatformUserIdPresent")->boolean(true) ||
        !object->get("ClientRandomIdPresent")->boolean() ||
        object->get("GameVersion")->string() != "1.26.52" ||
        object->get("DeviceModel")->string() != "Phone\nmodel")
        throw std::runtime_error("Diagnostic leaked private data or lost metadata");
    if (solar::clientDataDiagnostic("invalid") != "{\"invalid\":true}")
        throw std::runtime_error("Invalid payload handling failed");
    const std::string vanilla = R"json({"GameVersion":"1.26.52","DeviceOS":8,"DeviceModel":"Unknown (Desktop)","DeviceId":"test-device","ClientRandomId":-9223372036854775808,"TrustedSkin":true,"PremiumSkin":true,"CurrentInputMode":1,"DefaultInputMode":1,"MaxViewDistance":77,"CompatibleWithClientSideChunkGen":true})json";
    auto data = solar::readClientData("header." + Base64::encode(vanilla) + ".signature");
    solar::DeviceIdentity normal;
    normal.platformOnlineId = "must-not-be-injected";
    normal.apply(data);
    ClientConnectionRequest::applyClientDefaults(data, "motazmc.fr:19132", "Fixture", "1.26.52");
    data.mIsPartyLeader = true;
    data.mPartyId = "must-not-be-emitted";
    const auto serialized = ClientConnectionRequest::toJson(data);
    if (serialized.find("IsPartyLeader") != std::string::npos ||
        serialized.find("PartyId") != std::string::npos ||
        serialized.find("-9223372036854775808") == std::string::npos ||
        !data.mSelfSignedId.empty() || !data.mPlatformOnlineId.empty() || !data.mPlayFabId.empty() ||
        !data.mTrustedSkin || !data.mPremiumSkin || data.mDeviceOS != 8 ||
        data.mDeviceModel != "Unknown (Desktop)" || data.mMaxViewDistance != 77)
        throw std::runtime_error("Vanilla profile was modified or party claim was emitted");
    std::cout << "Login diagnostic privacy and vanilla profile checks passed\n";
}
