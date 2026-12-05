#include "solar/network/packs/ResourcePack.h"

#include "solar/core/JsonWriter.h"
#include "solar/network/packs/ZipArchive.h"

#include "Core/Json/Json.h"
#include "Protocol/Packets/ResourcePackDataInfoPacket.h"

#include <openssl/sha.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace solar {
namespace {

constexpr std::string_view kManifestName = "manifest.json";
constexpr size_t kMaximumArchiveSize = 256u * 1024u * 1024u;

struct Manifest {
    std::string uuid;
    std::string version;
    std::string name;
    std::string description;
    bool resources = false;
    bool data = false;
    bool scripts = false;
    bool worldTemplate = false;
};

size_t depth(const std::string &path) {
    return static_cast<size_t>(std::count(path.begin(), path.end(), '/'));
}

bool isManifest(const ZipEntry &entry) {
    const auto slash = entry.name.rfind('/');
    const auto base = slash == std::string::npos ? entry.name : entry.name.substr(slash + 1);
    return base == kManifestName;
}

const ZipEntry &findManifest(const ZipReader &reader) {
    const ZipEntry *best = nullptr;
    for (const auto &entry : reader.entries()) {
        if (isManifest(entry) && (best == nullptr || depth(entry.name) < depth(best->name))) {
            best = &entry;
        }
    }
    if (best == nullptr) {
        throw std::runtime_error("Resource pack has no manifest.json");
    }
    return *best;
}

std::string versionString(const json::Value *value) {
    if (value == nullptr) {
        return {};
    }
    if (value->isString()) {
        return value->mString;
    }
    if (!value->isArray()) {
        return {};
    }
    std::string result;
    for (const auto &part : value->mArray) {
        if (!result.empty()) {
            result += '.';
        }
        result += std::to_string(part->integer());
    }
    return result;
}

Manifest parseManifest(const std::string &text) {
    const auto root = json::parse(text);
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Resource pack manifest is not valid JSON");
    }
    const auto *header = root->get("header");
    if (header == nullptr || !header->isObject()) {
        throw std::runtime_error("Resource pack manifest has no header");
    }
    Manifest manifest;
    if (const auto *uuid = header->get("uuid")) {
        manifest.uuid = uuid->string();
    }
    if (const auto *name = header->get("name")) {
        manifest.name = name->string();
    }
    if (const auto *description = header->get("description")) {
        manifest.description = description->string();
    }
    manifest.version = versionString(header->get("version"));
    if (manifest.uuid.size() != 36 || manifest.version.empty()) {
        throw std::runtime_error("Resource pack manifest has an invalid UUID or version");
    }
    std::transform(manifest.uuid.begin(), manifest.uuid.end(), manifest.uuid.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    if (const auto *modules = root->get("modules"); modules != nullptr && modules->isArray()) {
        for (const auto &module : modules->mArray) {
            const auto *type = module->get("type");
            const auto value = type == nullptr ? std::string() : type->string();
            manifest.resources = manifest.resources || value == "resources";
            manifest.data = manifest.data || value == "data";
            manifest.scripts = manifest.scripts || value == "script" || value == "javascript";
            manifest.worldTemplate = manifest.worldTemplate || value == "world_template";
        }
    }
    return manifest;
}

std::string flatten(const ZipReader &reader, const std::string &prefix) {
    ZipWriter writer;
    for (const auto &entry : reader.entries()) {
        if (entry.isDirectory() || entry.name.compare(0, prefix.size(), prefix) != 0) {
            continue;
        }
        writer.add(entry.name.substr(prefix.size()), reader.read(entry));
    }
    return writer.finish();
}

std::string readFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not read " + path.string());
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

std::string archiveDirectory(const std::filesystem::path &directory) {
    std::vector<std::filesystem::path> files;
    for (const auto &item : std::filesystem::recursive_directory_iterator(directory)) {
        if (item.is_regular_file()) {
            files.push_back(item.path());
        }
    }
    std::sort(files.begin(), files.end());
    ZipWriter writer;
    for (const auto &file : files) {
        writer.add(std::filesystem::relative(file, directory).generic_string(), readFile(file));
    }
    return writer.finish();
}

void patchVersion(json::Value *object, int64_t patch) {
    if (object == nullptr || !object->isObject()) {
        return;
    }
    const auto version = object->mObject.find("version");
    if (version != object->mObject.end() && version->second->isArray() && version->second->mArray.size() == 3) {
        version->second->mArray[2] = json::Value::ofInteger(patch);
    }
}

std::string patchedManifest(const std::string &text, int64_t patch) {
    auto root = json::parse(text);
    if (root == nullptr || !root->isObject()) {
        throw std::runtime_error("Resource pack manifest is not valid JSON");
    }
    if (const auto header = root->mObject.find("header"); header != root->mObject.end()) {
        patchVersion(header->second.get(), patch);
    }
    if (const auto modules = root->mObject.find("modules");
        modules != root->mObject.end() && modules->second->isArray()) {
        for (auto &module : modules->second->mArray) {
            patchVersion(module.get(), patch);
        }
    }
    return json_writer::write(*root);
}

uint8_t packTypeFor(const Manifest &manifest) {
    if (manifest.worldTemplate) {
        return static_cast<uint8_t>(ResourcePackType::WorldTemplate);
    }
    if (manifest.data) {
        return static_cast<uint8_t>(ResourcePackType::DataAddOn);
    }
    if (manifest.resources) {
        return static_cast<uint8_t>(ResourcePackType::Resources);
    }
    return static_cast<uint8_t>(ResourcePackType::Addon);
}

}

std::shared_ptr<const ResourcePack> ResourcePack::fromArchive(std::string archive) {
    if (archive.empty() || archive.size() > kMaximumArchiveSize) {
        throw std::runtime_error("Resource pack archive has an invalid size");
    }
    Manifest manifest;
    {
        const ZipReader reader(archive);
        const auto &entry = findManifest(reader);
        manifest = parseManifest(reader.read(entry));
        const auto prefix = entry.name.substr(0, entry.name.size() - kManifestName.size());
        if (!prefix.empty()) {
            archive = flatten(reader, prefix);
        }
    }
    auto pack = std::make_shared<ResourcePack>();
    pack->uuid_ = manifest.uuid;
    pack->version_ = manifest.version;
    pack->name_ = manifest.name;
    pack->description_ = manifest.description;
    pack->packType_ = packTypeFor(manifest);
    pack->hasScripts_ = manifest.scripts;
    pack->isAddon_ = manifest.data;
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char *>(archive.data()), archive.size(), digest);
    pack->sha256_.assign(reinterpret_cast<const char *>(digest), sizeof(digest));
    pack->archive_ = std::move(archive);
    return pack;
}

std::shared_ptr<const ResourcePack> ResourcePack::fromPath(const std::filesystem::path &path) {
    if (std::filesystem::is_directory(path)) {
        return fromArchive(archiveDirectory(path));
    }
    return fromArchive(readFile(path));
}

std::shared_ptr<const ResourcePack> ResourcePack::withPatchVersion(int64_t patch) const {
    const ZipReader reader(archive_);
    ZipWriter writer;
    for (const auto &entry : reader.entries()) {
        if (entry.isDirectory()) {
            continue;
        }
        auto contents = reader.read(entry);
        writer.add(entry.name, entry.name == kManifestName ? patchedManifest(contents, patch) : contents);
    }
    return fromArchive(writer.finish());
}

const std::string &ResourcePack::uuid() const {
    return uuid_;
}

const std::string &ResourcePack::version() const {
    return version_;
}

const std::string &ResourcePack::name() const {
    return name_;
}

const std::string &ResourcePack::description() const {
    return description_;
}

const std::string &ResourcePack::archive() const {
    return archive_;
}

const std::string &ResourcePack::sha256() const {
    return sha256_;
}

uint8_t ResourcePack::packType() const {
    return packType_;
}

bool ResourcePack::hasScripts() const {
    return hasScripts_;
}

bool ResourcePack::isAddon() const {
    return isAddon_;
}

uint64_t ResourcePack::size() const {
    return archive_.size();
}

uint32_t ResourcePack::chunkCount() const {
    return static_cast<uint32_t>((archive_.size() + kChunkSize - 1) / kChunkSize);
}

std::string_view ResourcePack::chunk(uint32_t index) const {
    const size_t offset = static_cast<size_t>(index) * kChunkSize;
    if (offset >= archive_.size()) {
        return {};
    }
    return std::string_view(archive_).substr(offset, kChunkSize);
}

}
