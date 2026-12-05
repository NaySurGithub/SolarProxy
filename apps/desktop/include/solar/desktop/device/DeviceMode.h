#pragma once

#include "solar/desktop/servers/ServerHistory.h"
#include "solar/network/login/DeviceSpoofer.h"

#include <optional>
#include <string>

namespace solar::desktop {

DeviceIdentity chooseDeviceMode(ServerHistory &history);
std::optional<DeviceIdentity> deviceModeNamed(const std::string &name, ServerHistory &history);

}
