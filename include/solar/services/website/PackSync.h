#pragma once

#include "solar/core/Logger.h"
#include "solar/network/packs/ResourcePack.h"
#include "solar/services/website/WebsiteClient.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace solar {

struct SolarPacks {
    std::vector<std::shared_ptr<const ResourcePack>> top;
    std::vector<std::shared_ptr<const ResourcePack>> base;
    std::string visualsUuid;

    bool empty() const;
    std::vector<std::string> uuids() const;
    std::vector<std::shared_ptr<const ResourcePack>> stack(
        const std::vector<std::shared_ptr<const ResourcePack>> &custom = {}) const;
};

void synchronizePackDirectory(const WebsiteClient &website, const std::filesystem::path &directory,
                              const Logger &logger);

SolarPacks readSolarPacks(const std::filesystem::path &path);

SolarPacks loadSolarPacks(const WebsiteClient &website, const std::filesystem::path &directory,
                          const std::filesystem::path &fallbackPath, const Logger &logger);

}
