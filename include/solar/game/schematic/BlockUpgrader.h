#pragma once

#include "Core/NBT/Tag.h"

#include <cstdint>
#include <optional>
#include <string>

namespace solar {

struct VersionedBlockState {
    std::string name;
    Tag states = Tag::ofCompound();
    int32_t version = 0;
};

inline constexpr int32_t kCurrentBlockVersion = 18040335;

VersionedBlockState upgradeBlockState(VersionedBlockState state);
std::optional<VersionedBlockState> resolveBedrockState(const VersionedBlockState &state);

}
