#include "solar/network/login/ClientData.h"

#include "Network/ConnectionRequest.h"
#include "Network/JsonText.h"

#include <initializer_list>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace solar {
namespace {

template <class T> using FieldList = std::initializer_list<std::pair<const char *, T ClientData::*>>;

template <class T> void copyFields(const json::Value &object, ClientData &data, FieldList<T> fields) {
    for (const auto &[name, member] : fields) {
        const auto *value = object.get(name);
        if (value == nullptr) {
            continue;
        }
        if constexpr (std::is_same_v<T, std::string>) {
            data.*member = value->string(data.*member);
        } else if constexpr (std::is_same_v<T, bool>) {
            data.*member = value->boolean(data.*member);
        } else {
            data.*member = value->integer(data.*member);
        }
    }
}

const FieldList<std::string> kStringFields = {
    {"ArmSize", &ClientData::mArmSize},
    {"CapeData", &ClientData::mCapeData},
    {"CapeId", &ClientData::mCapeId},
    {"DeviceModel", &ClientData::mDeviceModel},
    {"DeviceId", &ClientData::mDeviceId},
    {"GameVersion", &ClientData::mGameVersion},
    {"LanguageCode", &ClientData::mLanguageCode},
    {"PlatformOfflineId", &ClientData::mPlatformOfflineId},
    {"PlatformOnlineId", &ClientData::mPlatformOnlineId},
    {"SelfSignedId", &ClientData::mSelfSignedId},
    {"ServerAddress", &ClientData::mServerAddress},
    {"SkinAnimationData", &ClientData::mSkinAnimationData},
    {"SkinData", &ClientData::mSkinData},
    {"SkinGeometryData", &ClientData::mSkinGeometry},
    {"SkinGeometryDataEngineVersion", &ClientData::mSkinGeometryVersion},
    {"SkinId", &ClientData::mSkinId},
    {"PlayFabId", &ClientData::mPlayFabId},
    {"SkinResourcePatch", &ClientData::mSkinResourcePatch},
    {"SkinColor", &ClientData::mSkinColor},
    {"ThirdPartyName", &ClientData::mThirdPartyName},
    {"PartyId", &ClientData::mPartyId},
    {"Nonce", &ClientData::mNonce},
    {"ProfileHash", &ClientData::mProfileHash},
};

const FieldList<int> kIntegerFields = {
    {"CapeImageHeight", &ClientData::mCapeImageHeight},
    {"CapeImageWidth", &ClientData::mCapeImageWidth},
    {"CurrentInputMode", &ClientData::mCurrentInputMode},
    {"DefaultInputMode", &ClientData::mDefaultInputMode},
    {"DeviceOS", &ClientData::mDeviceOS},
    {"GuiScale", &ClientData::mGuiScale},
    {"ClientEditorConnectionIntent", &ClientData::mClientEditorConnectionIntent},
    {"SkinImageHeight", &ClientData::mSkinImageHeight},
    {"SkinImageWidth", &ClientData::mSkinImageWidth},
    {"UIProfile", &ClientData::mUIProfile},
    {"MaxViewDistance", &ClientData::mMaxViewDistance},
    {"MemoryTier", &ClientData::mMemoryTier},
    {"PlatformType", &ClientData::mPlatformType},
    {"GraphicsMode", &ClientData::mGraphicsMode},
};

const FieldList<bool> kBooleanFields = {
    {"CapeOnClassicSkin", &ClientData::mCapeOnClassicSkin},
    {"FilterProfanity", &ClientData::mFilterProfanity},
    {"ClientIsEditorCapable", &ClientData::mClientIsEditorCapable},
    {"PersonaSkin", &ClientData::mPersonaSkin},
    {"PremiumSkin", &ClientData::mPremiumSkin},
    {"TrustedSkin", &ClientData::mTrustedSkin},
    {"OverrideSkin", &ClientData::mOverrideSkin},
    {"CompatibleWithClientSideChunkGen", &ClientData::mCompatibleWithClientSideChunkGen},
    {"IsPartyLeader", &ClientData::mIsPartyLeader},
};

const FieldList<std::string> kRawJsonArrayFields = {
    {"AnimatedImageData", &ClientData::mAnimatedImageDataJson},
    {"PersonaPieces", &ClientData::mPersonaPiecesJson},
    {"PieceTintColors", &ClientData::mPieceTintColorsJson},
};

void copyRawJsonArrays(const json::Value &object, const std::string &payload, ClientData &data) {
    for (const auto &[name, member] : kRawJsonArrayFields) {
        const auto *value = object.get(name);
        if (value == nullptr || !value->isArray()) {
            continue;
        }
        std::string raw;
        if (JsonText::findMember(payload, name, false, raw)) {
            data.*member = std::move(raw);
        }
    }
}

}

ClientData readClientData(const std::string &clientJwt) {
    const auto payload = ConnectionRequest::readJwtPayload(clientJwt);
    const auto object = json::parse(payload);
    if (object == nullptr || !object->isObject()) {
        throw std::invalid_argument("Invalid client login data");
    }
    ClientData data;
    std::string randomId;
    if (JsonText::findMember(payload, "ClientRandomId", false, randomId)) {
        size_t used = 0;
        data.mClientRandomId = std::stoll(randomId, &used);
        if (used != randomId.size()) throw std::invalid_argument("Invalid client random ID");
    }
    copyFields(*object, data, kStringFields);
    copyFields(*object, data, kIntegerFields);
    copyFields(*object, data, kBooleanFields);
    copyRawJsonArrays(*object, payload, data);
    return data;
}

std::string clientDataDiagnostic(const std::string &payload) {
    const auto object = json::parse(payload);
    if (object == nullptr || !object->isObject()) return "{\"invalid\":true}";
    std::string result = "{";
    const auto append = [&](const std::string &name, const std::string &value) {
        if (result.size() > 1) result += ',';
        result += "\"" + name + "\":" + value;
    };
    for (const char *name : {"GameVersion", "DeviceModel", "LanguageCode", "ArmSize",
                             "DeviceOS", "CurrentInputMode", "DefaultInputMode", "GuiScale",
                             "UIProfile", "MemoryTier", "MaxViewDistance", "GraphicsMode",
                             "PlatformType", "SkinImageWidth", "SkinImageHeight",
                             "CapeImageWidth", "CapeImageHeight", "CompatibleWithClientSideChunkGen",
                             "ClientIsEditorCapable", "ClientEditorConnectionIntent", "FilterProfanity",
                             "PersonaSkin", "PremiumSkin", "TrustedSkin", "OverrideSkin",
                             "CapeOnClassicSkin", "ThirdPartyNameOnly", "IsPartyLeader"}) {
        const auto *value = object->get(name);
        std::string raw;
        if (value != nullptr && JsonText::findMember(payload, name, false, raw) && raw.size() <= 256 &&
            (value->isString() || value->isNumber() || raw == "true" || raw == "false")) {
            append(name, raw);
        }
    }
    for (const char *name : {"DeviceId", "SelfSignedId", "ClientRandomId", "PlatformOfflineId",
                             "PlatformOnlineId", "PlatformUserId", "PlayFabId", "SkinId",
                             "SkinData", "SkinGeometryData", "SkinResourcePatch", "CapeData"}) {
        const auto *value = object->get(name);
        const bool present = value != nullptr &&
            ((value->isString() && !value->string().empty()) ||
             (value->isNumber() && value->number() != 0));
        append(std::string(name) + "Present", present ? "true" : "false");
    }
    return result + '}';
}

}
