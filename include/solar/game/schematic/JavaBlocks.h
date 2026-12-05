#pragma once

#include "solar/game/schematic/BlockUpgrader.h"

#include <cstdint>
#include <map>
#include <string>

namespace solar {

struct JavaBlockState {
    std::string name;
    std::map<std::string, std::string> properties;

    std::string str() const;
};

JavaBlockState parseJavaState(const std::string &value);
VersionedBlockState resolveJavaState(JavaBlockState state);
VersionedBlockState resolveLegacyJavaBlock(uint16_t id, uint8_t metadata);

}
