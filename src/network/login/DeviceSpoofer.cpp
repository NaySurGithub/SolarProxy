#include "solar/network/login/DeviceSpoofer.h"

#include "Network/Crypto/Base64.h"

#include <openssl/sha.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>

namespace solar {
namespace {

enum DeviceOS {
    kDeviceAndroid = 1,
    kDeviceIOS = 2,
    kDeviceOSX = 3,
    kDeviceWin10 = 7,
    kDeviceOrbis = 11,
    kDeviceNX = 12,
    kDeviceXbox = 13
};

enum InputMode {
    kInputMouse = 1,
    kInputTouch = 2,
    kInputGamePad = 3
};

constexpr int kSpoofedMaxViewDistance = 32;
constexpr size_t kHexDeviceIdBytes = 16;
constexpr size_t kBase64DeviceIdBytes = 32;

std::string randomBytes(size_t count) {
    std::random_device device;
    std::uniform_int_distribution<int> distribution(0, 255);
    std::string bytes(count, '\0');
    for (auto &byte : bytes) {
        byte = static_cast<char>(distribution(device));
    }
    return bytes;
}

std::string hex(const std::string &bytes, bool upper) {
    std::string result;
    char digits[3];
    for (const char byte : bytes) {
        std::snprintf(digits, sizeof(digits), upper ? "%02X" : "%02x", static_cast<unsigned char>(byte));
        result += digits;
    }
    return result;
}

std::string uuidText(const std::string &bytes) {
    const auto text = hex(bytes.substr(0, kHexDeviceIdBytes), false);
    return text.substr(0, 8) + "-" + text.substr(8, 4) + "-" + text.substr(12, 4) + "-" + text.substr(16, 4) + "-" +
           text.substr(20);
}

std::string uuidV4() {
    auto bytes = randomBytes(kHexDeviceIdBytes);
    bytes[6] = static_cast<char>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<char>((bytes[8] & 0x3f) | 0x80);
    return uuidText(bytes);
}

std::string formatDeviceId(int deviceOS, const std::string &bytes) {
    switch (deviceOS) {
    case kDeviceIOS:
        return hex(bytes.substr(0, kHexDeviceIdBytes), true);
    case kDeviceOrbis:
        return uuidText(bytes);
    case kDeviceXbox:
        return Base64::encode(bytes.substr(0, kBase64DeviceIdBytes));
    default:
        return hex(bytes.substr(0, kHexDeviceIdBytes), false);
    }
}

}

const DeviceProfile &normalDeviceProfile() {
    static const DeviceProfile profile{"normal", "Normal device", 0, {}, 0, 0, 0};
    return profile;
}

const std::vector<DeviceProfile> &spoofDeviceProfiles() {
    static const std::vector<DeviceProfile> profiles = {
        {"ps5", "PlayStation 5", kDeviceOrbis, "PlayStation 5", kInputGamePad, 0, 4},
        {"ps4", "PlayStation 4", kDeviceOrbis, "PlayStation 4", kInputGamePad, 0, 3},
        {"windows_10", "Windows 10", kDeviceWin10, "Windows 10 PC", kInputMouse, 0, 4},
        {"windows_11", "Windows 11", kDeviceWin10, "Windows 11 PC", kInputMouse, 0, 4},
        {"android_touch", "Android (Touch)", kDeviceAndroid, "Samsung SM-S928B", kInputTouch, 1, 4},
        {"xbox", "Xbox Series X|S", kDeviceXbox, "Xbox Series X", kInputGamePad, 0, 4},
        {"ios", "iPhone (iOS)", kDeviceIOS, "iPhone17,2", kInputTouch, 1, 4},
        {"switch", "Nintendo Switch", kDeviceNX, "Nintendo Switch", kInputGamePad, 0, 3},
        {"macos", "macOS", kDeviceOSX, "MacBookPro18,3", kInputMouse, 0, 4},
    };
    return profiles;
}

const DeviceProfile &findDeviceProfile(const std::string &id) {
    std::string normalized = id;
    normalized.erase(std::remove_if(normalized.begin(), normalized.end(),
                                    [](unsigned char character) {
                                        return std::isspace(character);
                                    }),
                     normalized.end());
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    const auto &profiles = spoofDeviceProfiles();
    const auto found = std::find_if(profiles.begin(), profiles.end(), [&normalized](const DeviceProfile &profile) {
        return profile.id == normalized;
    });
    return found == profiles.end() ? normalDeviceProfile() : *found;
}

std::string generateDeviceId(int deviceOS) {
    if (deviceOS == kDeviceOrbis) {
        return uuidV4();
    }
    return formatDeviceId(deviceOS, randomBytes(kBase64DeviceIdBytes));
}

std::string deterministicDeviceId(int deviceOS, const std::string &seed) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char *>(seed.data()), seed.size(), digest);
    return formatDeviceId(deviceOS, std::string(reinterpret_cast<const char *>(digest), sizeof(digest)));
}

namespace {

struct OperatingSystemIdentity {
    std::string name;
    int deviceOS = 0;
    std::string model;
    int inputMode = 0;
    int uiProfile = 0;
    int memoryTier = 0;
};

const std::string kOperatingSystemSeedPrefix = "solar-device:";

const std::vector<OperatingSystemIdentity> &operatingSystemIdentities() {
    static const std::vector<OperatingSystemIdentity> identities = {
        {"Android", 1, "SAMSUNG SM-S928B", kInputTouch, 1, 4},
        {"FireOS", 4, "KFTRWI", kInputTouch, 1, 3},
        {"Gear VR", 5, "SAMSUNG SM-G950F", kInputTouch, 1, 3},
        {"Linux", 15, "Linux", kInputMouse, 0, 4},
        {"MacOS", 3, "MacBookPro18,3", kInputMouse, 0, 4},
        {"Nintendo Switch", 12, "Nintendo Switch", kInputGamePad, 0, 3},
        {"Playstation", 11, "PlayStation 5", kInputGamePad, 0, 4},
        {"TV", 10, "AppleTV6,2", kInputGamePad, 0, 3},
        {"Windows 10", 8, "Windows 10 PC", kInputMouse, 0, 4},
        {"Windows 10 UWP", 7, "Windows 10 PC", kInputMouse, 0, 4},
        {"Xbox", 13, "Xbox Series X", kInputGamePad, 0, 4},
        {"iOS", 2, "iPhone17,2", kInputTouch, 1, 4},
    };
    return identities;
}

const OperatingSystemIdentity *findOperatingSystem(const std::string &name) {
    const auto &identities = operatingSystemIdentities();
    const auto found = std::find_if(identities.begin(), identities.end(), [&name](const OperatingSystemIdentity &entry) {
        return entry.name == name;
    });
    return found == identities.end() ? nullptr : &*found;
}

}

const std::vector<std::string> &deviceOperatingSystems() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> result;
        for (const auto &identity : operatingSystemIdentities()) {
            result.push_back(identity.name);
        }
        std::sort(result.begin(), result.end());
        return result;
    }();
    return names;
}

bool isDeviceOperatingSystem(const std::string &name) {
    return findOperatingSystem(name) != nullptr;
}

void applyDeviceOperatingSystem(ClientData &data, const std::string &name, const std::string &xuid) {
    const auto *identity = findOperatingSystem(name);
    if (identity == nullptr) {
        return;
    }
    data.mDeviceOS = identity->deviceOS;
    data.mDeviceModel = identity->model;
    data.mDefaultInputMode = identity->inputMode;
    data.mCurrentInputMode = identity->inputMode;
    data.mUIProfile = identity->uiProfile;
    data.mMemoryTier = identity->memoryTier;
    data.mDeviceId = deterministicDeviceId(identity->deviceOS, kOperatingSystemSeedPrefix + name + ":" + xuid);
}

bool DeviceIdentity::spoofed() const {
    return profile.id != normalDeviceProfile().id;
}

void DeviceIdentity::apply(ClientData &data) const {
    data.mThirdPartyName.clear();
    if (!spoofed()) {
        return;
    }
    if (!platformOnlineId.empty()) {
        data.mPlatformOnlineId = platformOnlineId;
    }
    data.mDeviceOS = profile.deviceOS;
    data.mDeviceModel = profile.deviceModel;
    data.mDeviceId = deviceId;
    data.mDefaultInputMode = profile.inputMode;
    data.mCurrentInputMode = profile.inputMode;
    data.mUIProfile = profile.uiProfile;
    data.mMemoryTier = profile.memoryTier;
    data.mMaxViewDistance = kSpoofedMaxViewDistance;
}

}
