#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace solar {

class BiomeStorage {
public:
    uint32_t at(size_t index) const;

private:
    friend bool decodeBiomes(const std::string &data, size_t offset, int baseSubChunk, int sections,
                             std::map<int, BiomeStorage> &out);

    uint8_t bits_ = 0;
    std::vector<uint32_t> words_;
    std::vector<uint32_t> palette_{0};
};

bool decodeBiomes(const std::string &data, size_t offset, int baseSubChunk, int sections,
                  std::map<int, BiomeStorage> &out);

std::string biomeName(uint32_t id);

}
