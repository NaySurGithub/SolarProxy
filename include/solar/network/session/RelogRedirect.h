#pragma once

#include "solar/network/net/Target.h"

#include <optional>

class BedrockConnection;
class TransferPacket;

namespace solar {

Target targetFromTransfer(const TransferPacket &packet);
std::optional<Target> readRelogRedirect(BedrockConnection &connection);

}
