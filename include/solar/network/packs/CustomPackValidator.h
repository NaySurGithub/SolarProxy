#pragma once

#include "solar/network/packs/ResourcePack.h"

#include <filesystem>
#include <memory>
#include <string>

namespace solar {

std::shared_ptr<const ResourcePack> readCustomPack(const std::filesystem::path &path);
std::shared_ptr<const ResourcePack> readCustomPack(std::string archive);

}
