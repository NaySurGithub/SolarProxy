#include "solar/desktop/device/DeviceMode.h"
#include "solar/desktop/cli/Console.h"

#include <algorithm>
#include <cctype>
#include <optional>

namespace solar::desktop {
namespace {

DeviceIdentity selectProfile(const DeviceProfile &profile, ServerHistory &history) {
    history.deviceProfile = profile.id;
    DeviceIdentity identity;
    identity.profile = profile;
    if (!identity.spoofed()) {
        return identity;
    }
    auto &deviceId = history.spoofDeviceIds[profile.id];
    if (deviceId.empty()) {
        deviceId = generateDeviceId(profile.deviceOS);
    }
    identity.deviceId = deviceId;
    return identity;
}

std::optional<DeviceProfile> chooseSpoofedDevice() {
    const auto &profiles = spoofDeviceProfiles();
    for (;;) {
        console::printLine();
        console::printHeading("Select a spoofed device:");
        for (size_t index = 0; index < profiles.size(); ++index) {
            console::printOption(std::to_string(index + 1), profiles[index].name);
        }
        console::printOption("0", "Back");
        console::printLine();
        const auto choice = console::readChoice("Select a device", static_cast<int>(profiles.size()));
        if (!choice || *choice == 0) {
            return std::nullopt;
        }
        if (*choice > 0) {
            return profiles[static_cast<size_t>(*choice - 1)];
        }
    }
}

}

DeviceIdentity chooseDeviceMode(ServerHistory &history) {
    for (;;) {
        console::printHeading("Select a device mode:");
        console::printOption("1", "Normal device");
        console::printOption("2", "Device spoofer");
        console::printLine();
        const auto choice = console::readChoice("Select an option", 2);
        if (!choice || *choice == 1) {
            return selectProfile(normalDeviceProfile(), history);
        }
        if (*choice == 2) {
            if (const auto profile = chooseSpoofedDevice()) {
                return selectProfile(*profile, history);
            }
        }
        console::printLine();
    }
}

std::optional<DeviceIdentity> deviceModeNamed(const std::string &name, ServerHistory &history) {
    const auto lowered = [](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        return text;
    };
    const auto wanted = lowered(name);
    if (wanted == "normal" || wanted == lowered(normalDeviceProfile().id)) {
        return selectProfile(normalDeviceProfile(), history);
    }
    for (const auto &profile : spoofDeviceProfiles()) {
        if (lowered(profile.id) == wanted || lowered(profile.name) == wanted) {
            return selectProfile(profile, history);
        }
    }
    return std::nullopt;
}

}
