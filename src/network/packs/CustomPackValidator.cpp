#include "solar/network/packs/CustomPackValidator.h"

#include "solar/network/packs/ZipArchive.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace solar {
namespace {

constexpr uint64_t kMaximumArchiveSize = 100ull * 1024ull * 1024ull;
constexpr uint64_t kMaximumUncompressedSize = 512ull * 1024ull * 1024ull;
constexpr size_t kMaximumEntries = 4096;
constexpr uint32_t kMaximumManifestSize = 1024u * 1024u;
const std::string kManifestName = "manifest.json";
const std::set<std::string> kAllowedModules = {"resources", "client_data", "interface"};

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::string baseName(const std::string &name) {
    const auto slash = name.find_last_of("/\\");
    return slash == std::string::npos ? name : name.substr(slash + 1);
}

bool unsafePath(const std::string &name) {
    if (name.empty() || name.find('\0') != std::string::npos) {
        return true;
    }
    std::string normalized = name;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    if (normalized.front() == '/') {
        return true;
    }
    std::stringstream parts(normalized);
    std::string part;
    while (std::getline(parts, part, '/')) {
        if (part == ".." || part == ".") {
            return true;
        }
    }
    return normalized.find("//") != std::string::npos;
}

bool validUuid(const std::string &text) {
    if (text.size() != 36) {
        return false;
    }
    bool nonZero = false;
    for (size_t index = 0; index < text.size(); ++index) {
        const char character = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (character != '-') {
                return false;
            }
            continue;
        }
        if (!std::isxdigit(static_cast<unsigned char>(character))) {
            return false;
        }
        nonZero = nonZero || character != '0';
    }
    return nonZero;
}

void validateManifest(const std::string &text) {
    const auto root = json::parse(text);
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("invalid resource pack manifest");
    }
    const auto *header = root->get("header");
    const auto *name = header == nullptr ? nullptr : header->get("name");
    const auto *uuid = header == nullptr ? nullptr : header->get("uuid");
    if (name == nullptr || uuid == nullptr || name->string().find_first_not_of(" \t\r\n") == std::string::npos ||
        !validUuid(uuid->string())) {
        throw std::runtime_error("manifest header must contain a name and UUID");
    }
    std::set<std::string> uuids = {lower(uuid->string())};
    bool resourceModule = false;
    const auto *modules = root->get("modules");
    if (modules != nullptr && modules->isArray()) {
        for (const auto &module : modules->mArray) {
            const auto *moduleUuid = module->get("uuid");
            const auto identifier = moduleUuid == nullptr ? std::string() : lower(moduleUuid->string());
            if (!validUuid(identifier) || !uuids.insert(identifier).second) {
                throw std::runtime_error("manifest contains an invalid or duplicate module UUID");
            }
            const auto *type = module->get("type");
            const auto value = type == nullptr ? std::string() : type->string();
            if (kAllowedModules.count(value) == 0) {
                throw std::runtime_error("module type \"" + value + "\" is not allowed in a custom resource pack");
            }
            resourceModule = true;
        }
    }
    if (!resourceModule) {
        throw std::runtime_error("manifest must contain a resource module");
    }
}

}

std::shared_ptr<const ResourcePack> readCustomPack(const std::filesystem::path &path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        throw std::runtime_error("custom resource pack must be a .zip or .mcpack file");
    }
    const auto size = std::filesystem::file_size(path, error);
    if (error || size < 1 || size > kMaximumArchiveSize) {
        throw std::runtime_error("custom resource pack exceeds the 100 MiB limit");
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("could not read custom resource pack");
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    return readCustomPack(contents.str());
}

std::shared_ptr<const ResourcePack> readCustomPack(std::string archive) {
    if (archive.empty() || archive.size() > kMaximumArchiveSize) {
        throw std::runtime_error("custom resource pack exceeds the 100 MiB limit");
    }
    std::string manifest;
    {
        const ZipReader reader(archive);
        if (reader.entries().empty() || reader.entries().size() > kMaximumEntries) {
            throw std::runtime_error("custom resource pack must contain between 1 and 4096 entries");
        }
        uint64_t uncompressed = 0;
        size_t manifests = 0;
        for (const auto &entry : reader.entries()) {
            if (unsafePath(entry.name)) {
                throw std::runtime_error("unsafe ZIP entry path \"" + entry.name + "\"");
            }
            uncompressed += entry.uncompressedSize;
            if (uncompressed > kMaximumUncompressedSize) {
                throw std::runtime_error("custom resource pack exceeds the 512 MiB extracted-size limit");
            }
            if (entry.isDirectory() || baseName(entry.name) != kManifestName) {
                continue;
            }
            ++manifests;
            if (entry.uncompressedSize == 0 || entry.uncompressedSize > kMaximumManifestSize) {
                throw std::runtime_error("manifest.json is empty or too large");
            }
            manifest = reader.read(entry);
        }
        if (manifests != 1) {
            throw std::runtime_error("archive must contain exactly one manifest.json");
        }
    }
    validateManifest(manifest);
    return ResourcePack::fromArchive(std::move(archive));
}

}
