#pragma once

#include <cstdint>
#include <string>

namespace solar {

struct BlockLightInfo {
    uint8_t emission = 0;
    uint8_t filter = 0;
};

const BlockLightInfo &blockLight(const std::string &name);

}
