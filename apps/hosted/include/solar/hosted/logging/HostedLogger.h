#pragma once

#include "solar/core/Logger.h"

#include <filesystem>

namespace solar::hosted {

Logger createHostedLogger(const std::filesystem::path &dataDirectory, bool enabled);

}
