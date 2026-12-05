#include "solar/desktop/packs/PackLoader.h"

#include "solar/desktop/platform/Paths.h"
#include "solar/network/packs/CustomPackValidator.h"
#include "solar/services/website/PackSync.h"
#include "solar/services/website/WebsiteClient.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <string_view>

namespace solar::desktop {
namespace {

constexpr std::string_view kLogCategory = "pack";
const std::string kPackDirectory = "pack";
const std::string kCustomDirectory = "custom_packs";
const std::string kManifestName = "manifest.json";
const std::string kIndexName = "packs.json";
constexpr const char *kLocalPacksVariable = "SOLAR_PACK_DIR";

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::vector<std::filesystem::path> candidates() {
    const auto executable = executableDirectory();
    return {executable / kPackDirectory, executable / ".." / kPackDirectory, std::filesystem::path(kPackDirectory),
            std::filesystem::path("..") / kPackDirectory};
}

bool installed(const std::filesystem::path &directory) {
    std::error_code error;
    return std::filesystem::exists(directory / kIndexName, error) ||
           std::filesystem::exists(directory / kManifestName, error);
}

std::filesystem::path updateTarget(const std::vector<std::filesystem::path> &directories) {
    for (const auto &directory : directories) {
        if (installed(directory)) {
            return directory;
        }
    }
    return directories.front();
}

WebsiteClient website() {
    const char *configured = std::getenv("SOLAR_WEBSITE_URL");
    return WebsiteClient(configured != nullptr ? configured : "", {});
}

void ensure(const std::filesystem::path &directory, const Logger &logger) {
    const bool present = installed(directory);
    try {
        synchronizePackDirectory(website(), directory, logger);
    } catch (const std::exception &error) {
        if (!present) {
            throw std::runtime_error(std::string("Could not download the resource pack: ") + error.what());
        }
        logger.warning(kLogCategory, std::string("Keeping the installed resource pack: ") + error.what());
    }
}

std::vector<std::shared_ptr<const ResourcePack>> customPacks(const std::filesystem::path &directory,
                                                             const std::vector<std::string> &solarUuids,
                                                             const Logger &logger) {
    std::filesystem::create_directories(directory);
    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto extension = lower(entry.path().extension().string());
        if (extension == ".zip" || extension == ".mcpack") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end(), [](const auto &left, const auto &right) {
        return lower(left.filename().string()) < lower(right.filename().string());
    });
    std::vector<std::shared_ptr<const ResourcePack>> packs;
    std::set<std::string> seen(solarUuids.begin(), solarUuids.end());
    for (const auto &file : files) {
        const auto name = file.filename().string();
        std::shared_ptr<const ResourcePack> pack;
        try {
            pack = readCustomPack(file);
        } catch (const std::exception &error) {
            logger.warning(kLogCategory, "Custom resource pack " + name + " ignored: " + error.what());
            continue;
        }
        if (!seen.insert(pack->uuid()).second) {
            logger.warning(kLogCategory, "Duplicate custom resource pack " + name + " ignored (" + pack->uuid() + ")");
            continue;
        }
        packs.push_back(std::move(pack));
    }
    return packs;
}

LoadedPacks loadLocalPacks(const std::filesystem::path &directory, const Logger &logger) {
    const auto solar = readSolarPacks(directory);
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const auto patch = static_cast<int64_t>(seconds % 65000 + 1);
    const auto rebuild = [patch](const std::vector<std::shared_ptr<const ResourcePack>> &packs) {
        std::vector<std::shared_ptr<const ResourcePack>> result;
        for (const auto &pack : packs) {
            result.push_back(pack->withPatchVersion(patch));
        }
        return result;
    };
    SolarPacks local{rebuild(solar.top), rebuild(solar.base), solar.visualsUuid};
    logger.warning(kLogCategory, "Using the local resource packs in " + directory.string() + " (" +
                                     kLocalPacksVariable + "), version patch " + std::to_string(patch));
    return {local.stack(customPacks(executableDirectory() / kCustomDirectory, local.uuids(), logger)),
            local.visualsUuid};
}

}

LoadedPacks loadPacks(const Logger &logger) {
    if (const char *local = std::getenv(kLocalPacksVariable); local != nullptr && *local != '\0') {
        return loadLocalPacks(local, logger);
    }
    const auto directories = candidates();
    ensure(updateTarget(directories), logger);
    for (const auto &directory : directories) {
        if (!installed(directory)) {
            continue;
        }
        const auto solar = readSolarPacks(directory);
        return {solar.stack(customPacks(directory.parent_path() / kCustomDirectory, solar.uuids(), logger)),
                solar.visualsUuid};
    }
    throw std::runtime_error("pack/ not found next to the executable or in its parent directory");
}

}
