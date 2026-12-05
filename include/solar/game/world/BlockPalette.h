#pragma once

#include "Core/NBT/Tag.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class StartGamePacket;

namespace solar {

inline constexpr uint32_t kImplicitAir = 0xFFFFFFFFu;

struct BlockState {
    std::string name;
    Tag states;
    uint32_t hash = 0;
};

class BlockPalette {
public:
    BlockPalette();

    static const BlockState *vanillaState(const std::string &name, const Tag &states);

    void configure(const StartGamePacket &packet);

    bool ready() const;
    bool hashed() const;
    const BlockState &air() const;
    const BlockState *state(uint32_t networkId) const;
    std::optional<uint32_t> networkId(const Tag &state) const;
    void forEachState(const std::function<void(uint32_t networkId, const BlockState &state)> &visit) const;

private:
    struct VanillaData;

    static std::shared_ptr<const VanillaData> vanilla();

    std::shared_ptr<const VanillaData> vanilla_;
    std::vector<BlockState> custom_;
    std::vector<const BlockState *> sequential_;
    std::unordered_map<uint32_t, const BlockState *> byHash_;
    std::unordered_map<uint32_t, uint32_t> sequentialByHash_;
    bool hashed_ = false;
};

}
