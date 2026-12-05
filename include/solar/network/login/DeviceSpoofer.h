#pragma once

#include "Network/Client/ClientConnectionRequest.h"

#include <string>
#include <vector>

namespace solar {

struct DeviceProfile {
    std::string id;
    std::string name;
    int deviceOS = 0;
    std::string deviceModel;
    int inputMode = 0;
    int uiProfile = 0;
    int memoryTier = 0;
};

const DeviceProfile &normalDeviceProfile();
const std::vector<DeviceProfile> &spoofDeviceProfiles();
const DeviceProfile &findDeviceProfile(const std::string &id);
std::string generateDeviceId(int deviceOS);
std::string deterministicDeviceId(int deviceOS, const std::string &seed);

const std::vector<std::string> &deviceOperatingSystems();
bool isDeviceOperatingSystem(const std::string &name);
void applyDeviceOperatingSystem(ClientData &data, const std::string &name, const std::string &xuid);

struct DeviceIdentity {
    DeviceProfile profile = normalDeviceProfile();
    std::string deviceId;
    std::string platformOnlineId;

    bool spoofed() const;
    void apply(ClientData &data) const;
};

}
