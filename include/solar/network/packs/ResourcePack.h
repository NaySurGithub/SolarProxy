#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace solar {

class ResourcePack {
public:
    static constexpr size_t kChunkSize = 128 * 1024;

    static std::shared_ptr<const ResourcePack> fromArchive(std::string archive);
    static std::shared_ptr<const ResourcePack> fromPath(const std::filesystem::path &path);

    std::shared_ptr<const ResourcePack> withPatchVersion(int64_t patch) const;

    const std::string &uuid() const;
    const std::string &version() const;
    const std::string &name() const;
    const std::string &description() const;
    const std::string &archive() const;
    const std::string &sha256() const;
    uint8_t packType() const;
    bool hasScripts() const;
    bool isAddon() const;

    uint64_t size() const;
    uint32_t chunkCount() const;
    std::string_view chunk(uint32_t index) const;

private:
    std::string uuid_;
    std::string version_;
    std::string name_;
    std::string description_;
    std::string archive_;
    std::string sha256_;
    uint8_t packType_ = 0;
    bool hasScripts_ = false;
    bool isAddon_ = false;
};

}
