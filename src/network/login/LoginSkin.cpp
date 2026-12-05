#include "solar/network/login/LoginSkin.h"

#include "solar/core/Hash.h"

#include "Core/Json/Json.h"
#include "Network/Crypto/Base64.h"
#include "Protocol/Types/SerializedSkin.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

namespace solar {
namespace resources {
extern const unsigned char kDefaultSkinGeometry[];
extern const std::size_t kDefaultSkinGeometrySize;
}

namespace {

constexpr std::array<int, 4> kSkinSides = {64, 128, 256, 512};
constexpr std::array<std::pair<int, int>, 4> kCapeSizes = {{{64, 32}, {128, 64}, {256, 128}, {1024, 512}}};
constexpr size_t kMaximumGeometryBytes = 1024 * 1024;
constexpr int kMaximumClassicSide = 128;
const std::string kWideGeometry = "geometry.humanoid.custom";
const std::string kSlimGeometry = "geometry.humanoid.customSlim";
const std::string kClassicPackId = "c18e65aa-7b21-4637-9b63-8ad63622ef01";
const std::string kImportedPackId = "aaaaaaaa-7b21-4637-9b63-8ad63622ef01";

std::string classicGeometryName(const std::string &arms) {
    return arms == "slim" ? kSlimGeometry : kWideGeometry;
}

std::string classicSkinId(const std::string &arms) {
    return kClassicPackId + (arms == "slim" ? ".CustomSlim" : ".Custom");
}

std::string decoded(const std::string &encoded, const char *field) {
    std::string bytes;
    if (encoded.size() % 4 != 0 || !Base64::decode(encoded, bytes) || Base64::encode(bytes) != encoded) {
        throw std::invalid_argument(std::string(field) + " is not valid Base64");
    }
    return bytes;
}

void requireJsonObject(const std::string &encoded, const char *field) {
    if (encoded.size() > kMaximumGeometryBytes) {
        throw std::invalid_argument(std::string(field) + " exceeds the geometry size limit");
    }
    const auto value = json::parse(encoded);
    if (!value || !value->isObject()) {
        throw std::invalid_argument(std::string(field) + " must contain a JSON object");
    }
}

std::string bodyGeometry(const std::string &data, const std::string &arms) {
    requireJsonObject(data, "Skin geometry");
    const auto root = json::parse(data);
    std::string first;
    const auto remember = [&](const std::string &name) {
        if (first.empty() && !name.empty() && name != "geometry.cape") {
            first = name;
        }
        return name == classicGeometryName(arms);
    };
    if (const auto *entries = root->get("minecraft:geometry"); entries && entries->isArray()) {
        for (const auto &entry : entries->mArray) {
            const auto *description = entry->get("description");
            const auto *identifier = description ? description->get("identifier") : nullptr;
            const auto name = identifier ? identifier->string() : std::string();
            if (remember(name)) {
                return name;
            }
        }
    } else {
        for (const auto &name : root->mKeys) {
            if (name.rfind("geometry.", 0) == 0 && root->get(name)->isObject() && remember(name)) {
                return name;
            }
        }
    }
    if (first.empty()) {
        throw std::invalid_argument("Skin model has no body geometry");
    }
    return first;
}

void mirrorFace(const std::string &source, std::string &target, int side, int sourceX, int sourceY, int targetX,
                int targetY, int width, int height) {
    const int scale = side / 64;
    for (int y = 0; y < height * scale; ++y) {
        for (int x = 0; x < width * scale; ++x) {
            const size_t from = static_cast<size_t>((sourceY * scale + y) * side + sourceX * scale + x) * 4;
            const size_t to = static_cast<size_t>((targetY * scale + y) * side + (targetX + width) * scale - x - 1) * 4;
            target.replace(to, 4, source, from, 4);
        }
    }
}

void normalizePixels(CustomSkin &skin) {
    const bool supported = std::find(kSkinSides.begin(), kSkinSides.end(), skin.width) != kSkinSides.end();
    if (!supported || (skin.height != skin.width && skin.height != skin.width / 2) ||
        skin.skinData.size() != static_cast<size_t>(skin.width) * skin.height * 4) {
        throw std::invalid_argument("Skin dimensions do not match a supported RGBA image");
    }
    if (skin.height != skin.width) {
        std::string square(static_cast<size_t>(skin.width) * skin.width * 4, '\0');
        square.replace(0, skin.skinData.size(), skin.skinData);
        for (const auto &[sourceX, targetX] : {std::pair{0, 16}, std::pair{40, 32}}) {
            mirrorFace(skin.skinData, square, skin.width, sourceX + 4, 16, targetX + 4, 48, 4, 4);
            mirrorFace(skin.skinData, square, skin.width, sourceX + 8, 16, targetX + 8, 48, 4, 4);
            for (const int face : {0, 4, 8, 12}) {
                const int destination = face == 0 ? 8 : face == 8 ? 0 : face;
                mirrorFace(skin.skinData, square, skin.width, sourceX + face, 20, targetX + destination, 52, 4, 12);
            }
        }
        skin.skinData = std::move(square);
        skin.height = skin.width;
    }
    if (skin.width > kMaximumClassicSide) {
        std::string reduced(kMaximumClassicSide * kMaximumClassicSide * 4, '\0');
        for (int y = 0; y < kMaximumClassicSide; ++y) {
            for (int x = 0; x < kMaximumClassicSide; ++x) {
                const size_t from = static_cast<size_t>((y * skin.width / kMaximumClassicSide) * skin.width +
                                                        x * skin.width / kMaximumClassicSide) *
                                    4;
                reduced.replace(static_cast<size_t>(y * kMaximumClassicSide + x) * 4, 4, skin.skinData, from, 4);
            }
        }
        skin.skinData = std::move(reduced);
        skin.width = skin.height = kMaximumClassicSide;
    }
}

void normalizeCape(CustomSkin &skin) {
    const auto size = std::pair{skin.capeWidth, skin.capeHeight};
    if (std::find(kCapeSizes.begin(), kCapeSizes.end(), size) == kCapeSizes.end() ||
        skin.capeData.size() != static_cast<size_t>(skin.capeWidth) * skin.capeHeight * 4) {
        skin.capeData.clear();
        skin.capeWidth = skin.capeHeight = 0;
    }
}

std::string capeId(const CustomSkin &skin) {
    if (skin.capeData.empty()) {
        return {};
    }
    std::string content;
    for (const uint32_t dimension : {static_cast<uint32_t>(skin.capeWidth), static_cast<uint32_t>(skin.capeHeight)}) {
        for (unsigned shift = 0; shift < 32; shift += 8) {
            content.push_back(static_cast<char>((dimension >> shift) & 255));
        }
    }
    content += skin.capeData;
    return "cape:" + hash::toHex(hash::sha256(content));
}

void writeSkin(ClientData &data, const CustomSkin &skin) {
    data.mSkinId = skin.id;
    data.mSkinData = Base64::encode(skin.skinData);
    data.mSkinImageWidth = skin.width;
    data.mSkinImageHeight = skin.height;
    data.mArmSize = skin.armSize;
    data.mSkinGeometry = Base64::encode(skin.geometryData);
    data.mSkinResourcePatch = Base64::encode(skin.resourcePatch);
    data.mSkinGeometryVersion = Base64::encode(skin.geometryVersion);
    data.mCapeData = Base64::encode(skin.capeData);
    data.mCapeImageWidth = skin.capeWidth;
    data.mCapeImageHeight = skin.capeHeight;
    data.mCapeId = capeId(skin);
    data.mCapeOnClassicSkin = !skin.capeData.empty();
    data.mSkinColor = "#b37b62";
    data.mAnimatedImageDataJson = "[]";
    data.mSkinAnimationData.clear();
    data.mPersonaPiecesJson = "[]";
    data.mPieceTintColorsJson = "[]";
    data.mPersonaSkin = false;
    data.mPremiumSkin = false;
    data.mTrustedSkin = false;
    data.mOverrideSkin = false;
    data.mProfileHash.clear();
    data.mPlayFabId.clear();
}

CustomSkin readSkin(const ClientData &data) {
    CustomSkin skin;
    skin.armSize = data.mArmSize == "slim" ? "slim" : "wide";
    skin.skinData = decoded(data.mSkinData, "SkinData");
    skin.width = data.mSkinImageWidth;
    skin.height = data.mSkinImageHeight;
    if (skin.skinData.empty()) {
        skin.width = skin.height = 64;
        skin.skinData.assign(64 * 64 * 4, '\xff');
    }
    normalizePixels(skin);
    const bool classic = data.mPersonaSkin || data.mSkinGeometry.empty();
    skin.id = data.mPersonaSkin || data.mSkinId.empty() ? classicSkinId(skin.armSize) : data.mSkinId;
    skin.geometryData = classic ? defaultSkinGeometry() : decoded(data.mSkinGeometry, "SkinGeometryData");
    requireJsonObject(skin.geometryData, "SkinGeometryData");
    skin.resourcePatch = classic || data.mSkinResourcePatch.empty()
                             ? skinResourcePatch(classicGeometryName(skin.armSize))
                             : decoded(data.mSkinResourcePatch, "SkinResourcePatch");
    requireJsonObject(skin.resourcePatch, "SkinResourcePatch");
    skin.geometryVersion = classic || data.mSkinGeometryVersion.empty()
                               ? "0.0.0"
                               : decoded(data.mSkinGeometryVersion, "SkinGeometryDataEngineVersion");
    skin.capeData = decoded(data.mCapeData, "CapeData");
    skin.capeWidth = data.mCapeImageWidth;
    skin.capeHeight = data.mCapeImageHeight;
    normalizeCape(skin);
    return skin;
}

}

std::string defaultSkinGeometry() {
    return std::string(reinterpret_cast<const char *>(resources::kDefaultSkinGeometry),
                       resources::kDefaultSkinGeometrySize);
}

std::string skinResourcePatch(const std::string &geometryIdentifier) {
    if (geometryIdentifier.empty()) {
        throw std::invalid_argument("Skin resource patch needs a geometry identifier");
    }
    return "{\"geometry\":{\"default\":\"" + json::escape(geometryIdentifier) + "\"}}";
}

std::pair<int, int> skinDimensions(size_t pixelBytes) {
    for (const int side : kSkinSides) {
        for (const int height : {side / 2, side}) {
            if (pixelBytes == static_cast<size_t>(side) * height * 4) {
                return {side, height};
            }
        }
    }
    throw std::invalid_argument("Skin texture has an unsupported RGBA byte length");
}

CustomSkin buildCustomSkin(std::string skinData, std::string capeData, std::string geometryData,
                           const std::string &armSize, const std::string &geometryVersion) {
    CustomSkin skin;
    const auto dimensions = skinDimensions(skinData.size());
    skin.width = dimensions.first;
    skin.height = dimensions.second;
    skin.skinData = std::move(skinData);
    normalizePixels(skin);
    skin.armSize = armSize == "slim" ? "slim" : "wide";
    skin.geometryData = geometryData.empty() ? defaultSkinGeometry() : std::move(geometryData);
    skin.geometryName = bodyGeometry(skin.geometryData, skin.armSize);
    skin.resourcePatch = skinResourcePatch(skin.geometryName);
    skin.geometryVersion = geometryVersion.empty() ? "0.0.0" : geometryVersion;
    skin.id = kImportedPackId + "." + hash::toHex(hash::sha256(skin.skinData));
    skin.capeData = std::move(capeData);
    for (const auto &[width, height] : kCapeSizes) {
        if (skin.capeData.size() == static_cast<size_t>(width) * height * 4) {
            skin.capeWidth = width;
            skin.capeHeight = height;
            break;
        }
    }
    normalizeCape(skin);
    return skin;
}

void applyClassicSkin(ClientData &data) {
    if (data.mPersonaSkin && !data.mSkinData.empty()) {
        return;
    }
    writeSkin(data, readSkin(data));
}

void applyCustomSkin(ClientData &data, const CustomSkin &skin) {
    writeSkin(data, skin);
}

SerializedSkin classicSkinForUpdate(const SerializedSkin &source) {
    if (source.mPersona && !source.mSkinData.mData.empty()) {
        return source;
    }
    ClientData data;
    data.mSkinId = source.mSkinId;
    data.mSkinData = Base64::encode(source.mSkinData.mData);
    data.mSkinImageWidth = source.mSkinData.mWidth;
    data.mSkinImageHeight = source.mSkinData.mHeight;
    data.mSkinGeometry = Base64::encode(source.mGeometryData);
    data.mSkinGeometryVersion = Base64::encode(source.mGeometryDataEngineVersion);
    data.mSkinResourcePatch = Base64::encode(source.mSkinResourcePatch);
    data.mArmSize = source.mArmsWide ? "wide" : "slim";
    data.mPersonaSkin = source.mPersona;
    data.mCapeData = Base64::encode(source.mCapeData.mData);
    data.mCapeImageWidth = source.mCapeData.mWidth;
    data.mCapeImageHeight = source.mCapeData.mHeight;
    const auto skin = readSkin(data);
    SerializedSkin result;
    result.mSkinId = skin.id;
    result.mSkinData = {skin.width, skin.height, skin.skinData};
    result.mCapeData = {skin.capeWidth, skin.capeHeight, skin.capeData};
    result.mSkinResourcePatch = skin.resourcePatch;
    result.mGeometryData = source.mGeometryData.empty() ? std::string() : skin.geometryData;
    result.mGeometryDataEngineVersion = skin.geometryVersion;
    result.mArmsWide = skin.armSize == "wide";
    result.mCapeId = capeId(skin);
    result.mFullSkinId = skin.id + (result.mCapeId.empty() ? "" : "_" + result.mCapeId);
    result.mCapeOnClassic = false;
    result.mPrimaryUser = true;
    result.mOverridingPlayerAppearance = false;
    result.mTrusted = false;
    return result;
}

}
