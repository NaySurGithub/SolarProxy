#pragma once

#include <array>
#include <cstddef>

class ItemRegistryPacket;
class StartGamePacket;

namespace solar {

inline constexpr size_t kXrayBlockCount = 9;

inline constexpr std::array<const char *, kXrayBlockCount> kXrayBlockIdentifiers = {
    "solar:3uvyho4_xray", "solar:23l3pbo_xray", "solar:md7tee_xray", "solar:3vdxil0_xray", "solar:3l3o23j_xray",
    "solar:38607f7_xray", "solar:jpikl77_xray", "solar:4v5ovpx_xray", "solar:an8ymsb_xray"};

bool injectXrayBlocks(StartGamePacket &packet);
bool injectXrayItems(ItemRegistryPacket &packet);

}
