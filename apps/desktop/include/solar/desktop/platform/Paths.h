#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace solar::desktop {

std::filesystem::path executableDirectory();
std::vector<std::string> localIPv4Addresses();

}
