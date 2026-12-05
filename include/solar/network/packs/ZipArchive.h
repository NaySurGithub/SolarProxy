#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace solar {

struct ZipEntry {
    std::string name;
    uint16_t method = 0;
    uint32_t crc32 = 0;
    uint32_t compressedSize = 0;
    uint32_t uncompressedSize = 0;
    uint32_t localHeaderOffset = 0;

    bool isDirectory() const;
};

class ZipReader {
public:
    explicit ZipReader(const std::string &archive);

    const std::vector<ZipEntry> &entries() const;
    const ZipEntry *find(const std::string &name) const;
    std::string read(const ZipEntry &entry) const;

private:
    const std::string &archive_;
    std::vector<ZipEntry> entries_;
};

class ZipWriter {
public:
    void add(const std::string &name, const std::string &data);
    std::string finish();

private:
    std::string output_;
    std::string centralDirectory_;
    uint16_t entryCount_ = 0;
};

}
