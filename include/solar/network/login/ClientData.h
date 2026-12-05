#pragma once

#include "Network/Client/ClientConnectionRequest.h"

#include <string>

namespace solar {

ClientData readClientData(const std::string &clientJwt);

std::string clientDataDiagnostic(const std::string &payload);

}
