#pragma once

#include "Network/BedrockConnection.h"

#include <string>

namespace solar {

std::string remoteAddress(const BedrockConnection &connection);

}
