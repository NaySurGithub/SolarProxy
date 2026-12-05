#pragma once

#include "Network/Client/ClientConnectionRequest.h"

#include <string>
#include <utility>

class SerializedSkin;

namespace solar {

struct CustomSkin {
    std::string skinData;
    std::string capeData;
    std::string geometryData;
    std::string geometryName;
    std::string armSize;
    std::string id;
    std::string resourcePatch;
    std::string geometryVersion = "0.0.0";
    int width = 0;
    int height = 0;
    int capeWidth = 0;
    int capeHeight = 0;
};

std::string defaultSkinGeometry();
std::string skinResourcePatch(const std::string &geometryIdentifier);
std::pair<int, int> skinDimensions(size_t pixelBytes);

CustomSkin buildCustomSkin(std::string skinData, std::string capeData, std::string geometryData,
                           const std::string &armSize, const std::string &geometryVersion = "0.0.0");
void applyClassicSkin(ClientData &data);
void applyCustomSkin(ClientData &data, const CustomSkin &skin);
SerializedSkin classicSkinForUpdate(const SerializedSkin &skin);

}
