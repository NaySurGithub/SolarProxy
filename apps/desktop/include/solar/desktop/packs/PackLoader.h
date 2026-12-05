#pragma once

#include "solar/core/Logger.h"
#include "solar/network/packs/ResourcePack.h"

#include <memory>
#include <string>
#include <vector>

namespace solar::desktop {

struct LoadedPacks {
    std::vector<std::shared_ptr<const ResourcePack>> stack;
    std::string visualsUuid;
};

LoadedPacks loadPacks(const Logger &logger);

}
