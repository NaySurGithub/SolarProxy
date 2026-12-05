#include "solar/services/website/PackSync.h"

#include "solar/core/Hash.h"
#include "solar/core/JsonWriter.h"
#include "solar/network/packs/ZipArchive.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace solar {
namespace {

constexpr std::string_view kLogCategory = "pack";
constexpr size_t kMaximumArchiveSize = 64u * 1024u * 1024u;
constexpr size_t kMaximumMetadataSize = 64u * 1024u;
constexpr size_t kMaximumEntries = 8192;
constexpr size_t kMaximumPacks = 16;
constexpr size_t kMaximumPackIdLength = 32;
constexpr uint32_t kMaximumEntrySize = 32u * 1024u * 1024u;
constexpr int kHttpOk = 200;
constexpr int kHttpNotFound = 404;
constexpr int kIndexFormat = 1;
const std::string kIndexName = "packs.json";
const std::string kManifestName = "manifest.json";
const std::string kVisualsPackId = "visuals";

struct Release {
    std::string version;
    std::string sha256;
};

struct PackEntry {
    std::string id;
    std::string layer;
    std::string uuid;
    std::string version;
    std::string sha256;
    std::string directory;
};

std::string readFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

void writeFile(const std::filesystem::path &path, const std::string &data) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << data;
        if (!file) {
            throw std::runtime_error("Could not write " + temporary.string());
        }
    }
    std::filesystem::rename(temporary, path);
}

std::string stringField(const json::Value &object, const char *key) {
    const auto *value = object.get(key);
    return value != nullptr && value->isString() ? value->mString : std::string();
}

bool isValidPackId(const std::string &id) {
    return !id.empty() && id.size() <= kMaximumPackIdLength &&
           std::all_of(id.begin(), id.end(), [](char character) {
               return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
                      character == '_' || character == '-';
           });
}

bool isValidSha256(const std::string &value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char character) {
               return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
           });
}

std::vector<PackEntry> parseEntries(const json::Value *packs, bool requireRemoteFields) {
    if (packs == nullptr || !packs->isArray() || packs->mArray.empty() || packs->mArray.size() > kMaximumPacks) {
        throw std::runtime_error("Pack list is empty or too long");
    }
    std::vector<PackEntry> entries;
    for (const auto &item : packs->mArray) {
        if (item == nullptr || !item->isObject()) {
            throw std::runtime_error("Pack list contains an invalid entry");
        }
        PackEntry entry{stringField(*item, "id"),      stringField(*item, "layer"),
                        stringField(*item, "uuid"),    stringField(*item, "version"),
                        stringField(*item, "sha256"), stringField(*item, "directory")};
        const bool duplicate = std::any_of(entries.begin(), entries.end(), [&entry](const PackEntry &existing) {
            return existing.id == entry.id;
        });
        const bool repository = !requireRemoteFields && !entry.directory.empty();
        if (!isValidPackId(entry.id) || duplicate || (entry.layer != "top" && entry.layer != "base") ||
            (repository ? !isValidPackId(entry.directory) : !isValidSha256(entry.sha256)) ||
            (requireRemoteFields && entry.uuid.size() != 36)) {
            throw std::runtime_error("Pack list contains an invalid entry: " + entry.id);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

std::vector<PackEntry> readIndex(const std::filesystem::path &directory) {
    const auto root = json::parse(readFile(directory / kIndexName));
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Installed " + kIndexName + " is invalid");
    }
    return parseEntries(root->get("packs"), false);
}

void writeIndex(const std::filesystem::path &directory, const std::string &revision,
                const std::vector<PackEntry> &entries) {
    auto root = json::Value::ofObject();
    root->set("format", json::Value::ofInteger(kIndexFormat));
    root->set("revision", json::Value::ofString(revision));
    auto packs = json::Value::ofArray();
    for (const auto &entry : entries) {
        auto pack = json::Value::ofObject();
        pack->set("id", json::Value::ofString(entry.id));
        pack->set("layer", json::Value::ofString(entry.layer));
        pack->set("uuid", json::Value::ofString(entry.uuid));
        pack->set("version", json::Value::ofString(entry.version));
        pack->set("sha256", json::Value::ofString(entry.sha256));
        packs->mArray.push_back(std::move(pack));
    }
    root->set("packs", std::move(packs));
    writeFile(directory / kIndexName, json_writer::write(*root));
}

std::string downloadVerified(const WebsiteClient &website, const std::string &path, const std::string &sha256) {
    const auto response = website.get(path, {}, kMaximumArchiveSize);
    if (response.mStatus != kHttpOk) {
        throw std::runtime_error("Pack download returned HTTP " + std::to_string(response.mStatus));
    }
    if (!hash::constantTimeEquals(hash::toHex(hash::sha256(response.mBody)), sha256)) {
        throw std::runtime_error("Downloaded pack failed checksum verification");
    }
    return response.mBody;
}

Release latestRelease(const WebsiteClient &website) {
    const auto response = website.get("/api/pack/latest", {}, kMaximumMetadataSize);
    if (response.mStatus != kHttpOk) {
        throw std::runtime_error("Pack metadata returned HTTP " + std::to_string(response.mStatus));
    }
    const auto root = json::parse(response.mBody);
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Pack metadata is invalid");
    }
    Release release{stringField(*root, "version"), stringField(*root, "sha256")};
    if (release.sha256.size() != 64) {
        throw std::runtime_error("Pack metadata has no valid checksum");
    }
    return release;
}

std::string installedVersion(const std::filesystem::path &directory) {
    const auto root = json::parse(readFile(directory / kManifestName));
    const auto *header = root == nullptr ? nullptr : root->get("header");
    const auto *version = header == nullptr ? nullptr : header->get("version");
    if (version == nullptr) {
        return {};
    }
    if (version->isString()) {
        return version->mString;
    }
    std::string result;
    for (const auto &part : version->mArray) {
        if (!result.empty()) {
            result += '.';
        }
        result += std::to_string(part->integer());
    }
    return result;
}

bool isSafeEntryName(const std::string &name) {
    if (name.empty() || name.front() == '/' || name.find(':') != std::string::npos) {
        return false;
    }
    const std::filesystem::path path(name);
    for (const auto &part : path) {
        if (part == "..") {
            return false;
        }
    }
    return true;
}

void extract(const std::string &archive, const std::filesystem::path &destination) {
    const ZipReader reader(archive);
    if (reader.entries().size() > kMaximumEntries) {
        throw std::runtime_error("Pack archive has too many entries");
    }
    for (const auto &entry : reader.entries()) {
        if (entry.isDirectory()) {
            continue;
        }
        if (!isSafeEntryName(entry.name) || entry.uncompressedSize > kMaximumEntrySize) {
            throw std::runtime_error("Pack archive contains an unsafe entry: " + entry.name);
        }
        const auto target = destination / std::filesystem::path(entry.name);
        std::filesystem::create_directories(target.parent_path());
        std::ofstream file(target, std::ios::binary | std::ios::trunc);
        file << reader.read(entry);
        if (!file) {
            throw std::runtime_error("Could not extract " + entry.name);
        }
    }
}

void replaceDirectory(const std::filesystem::path &incoming, const std::filesystem::path &directory) {
    std::error_code ignored;
    auto previous = directory;
    previous += ".previous";
    std::filesystem::remove_all(previous, ignored);
    const bool hadPrevious = std::filesystem::exists(directory);
    if (hadPrevious) {
        std::filesystem::rename(directory, previous);
    }
    std::error_code error;
    std::filesystem::rename(incoming, directory, error);
    if (error) {
        if (hadPrevious) {
            std::filesystem::rename(previous, directory, ignored);
        }
        throw std::runtime_error("Could not install the updated pack: " + error.message());
    }
    std::filesystem::remove_all(previous, ignored);
}

template <class Fill> void installDirectory(const std::filesystem::path &directory, Fill fill) {
    auto incoming = directory;
    incoming += ".incoming";
    std::error_code ignored;
    std::filesystem::remove_all(incoming, ignored);
    std::filesystem::create_directories(incoming);
    try {
        fill(incoming);
        replaceDirectory(incoming, directory);
    } catch (...) {
        std::filesystem::remove_all(incoming, ignored);
        throw;
    }
}

void synchronizeLegacy(const WebsiteClient &website, const std::filesystem::path &directory, const Logger &logger) {
    const auto release = latestRelease(website);
    if (std::filesystem::exists(directory / kManifestName) && installedVersion(directory) == release.version) {
        return;
    }
    const auto pack = ResourcePack::fromArchive(downloadVerified(website, "/api/pack/download", release.sha256));
    installDirectory(directory, [&pack](const std::filesystem::path &incoming) { extract(pack->archive(), incoming); });
    logger.info(kLogCategory, "Solar pack updated to " + release.version);
}

bool sameEntries(const std::vector<PackEntry> &left, const std::vector<PackEntry> &right) {
    return std::equal(left.begin(), left.end(), right.begin(), right.end(),
                      [](const PackEntry &a, const PackEntry &b) {
                          return a.id == b.id && a.layer == b.layer && a.sha256 == b.sha256;
                      });
}

}

bool SolarPacks::empty() const {
    return top.empty() && base.empty();
}

std::vector<std::string> SolarPacks::uuids() const {
    std::vector<std::string> result;
    for (const auto *list : {&top, &base}) {
        for (const auto &pack : *list) {
            result.push_back(pack->uuid());
        }
    }
    return result;
}

std::vector<std::shared_ptr<const ResourcePack>> SolarPacks::stack(
    const std::vector<std::shared_ptr<const ResourcePack>> &custom) const {
    std::vector<std::shared_ptr<const ResourcePack>> result(top);
    result.insert(result.end(), custom.begin(), custom.end());
    result.insert(result.end(), base.begin(), base.end());
    return result;
}

void synchronizePackDirectory(const WebsiteClient &website, const std::filesystem::path &directory,
                              const Logger &logger) {
    const auto response = website.get("/api/packs", {}, kMaximumMetadataSize);
    if (response.mStatus == kHttpNotFound) {
        synchronizeLegacy(website, directory, logger);
        return;
    }
    if (response.mStatus != kHttpOk) {
        throw std::runtime_error("Pack list returned HTTP " + std::to_string(response.mStatus));
    }
    const auto root = json::parse(response.mBody);
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Pack list is invalid");
    }
    const auto remote = parseEntries(root->get("packs"), true);
    const auto revision = stringField(*root, "revision");

    std::vector<PackEntry> installed;
    if (std::filesystem::exists(directory / kIndexName)) {
        try {
            installed = readIndex(directory);
        } catch (const std::exception &error) {
            logger.warning(kLogCategory, std::string("Reinstalling the Solar packs: ") + error.what());
        }
    }
    const auto isInstalled = [&](const PackEntry &entry) {
        return std::any_of(installed.begin(), installed.end(),
                           [&entry](const PackEntry &existing) {
                               return existing.id == entry.id && existing.sha256 == entry.sha256;
                           }) &&
               std::filesystem::exists(directory / entry.id / kManifestName);
    };
    if (sameEntries(installed, remote) && std::all_of(remote.begin(), remote.end(), isInstalled)) {
        return;
    }

    std::vector<std::string> updated;
    installDirectory(directory, [&](const std::filesystem::path &incoming) {
        for (const auto &entry : remote) {
            if (isInstalled(entry)) {
                std::filesystem::copy(directory / entry.id, incoming / entry.id,
                                      std::filesystem::copy_options::recursive);
                continue;
            }
            const auto pack = ResourcePack::fromArchive(
                downloadVerified(website, "/api/packs/" + entry.id + "/download", entry.sha256));
            if (pack->uuid() != entry.uuid) {
                throw std::runtime_error("Pack " + entry.id + " does not match its advertised UUID");
            }
            extract(pack->archive(), incoming / entry.id);
            updated.push_back(pack->name() + " " + pack->version());
        }
        writeIndex(incoming, revision, remote);
    });
    for (const auto &name : updated) {
        logger.info(kLogCategory, "Solar pack updated: " + name);
    }
}

SolarPacks readSolarPacks(const std::filesystem::path &path) {
    SolarPacks packs;
    if (!std::filesystem::exists(path / kIndexName)) {
        packs.top.push_back(ResourcePack::fromPath(path));
        return packs;
    }
    for (const auto &entry : readIndex(path)) {
        auto pack = ResourcePack::fromPath(path / (entry.directory.empty() ? entry.id : entry.directory));
        if (entry.id == kVisualsPackId) {
            packs.visualsUuid = pack->uuid();
        }
        (entry.layer == "top" ? packs.top : packs.base).push_back(std::move(pack));
    }
    return packs;
}

SolarPacks loadSolarPacks(const WebsiteClient &website, const std::filesystem::path &directory,
                          const std::filesystem::path &fallbackPath, const Logger &logger) {
    try {
        synchronizePackDirectory(website, directory, logger);
    } catch (const std::exception &error) {
        logger.warning(kLogCategory, std::string("Solar pack update failed: ") + error.what());
    }
    std::error_code ignored;
    if (std::filesystem::exists(directory / kIndexName, ignored) ||
        std::filesystem::exists(directory / kManifestName, ignored)) {
        return readSolarPacks(directory);
    }
    if (std::filesystem::exists(fallbackPath, ignored)) {
        return readSolarPacks(fallbackPath);
    }
    throw std::runtime_error("Solar resource packs are unavailable: no download, cache or " + fallbackPath.string());
}

}
