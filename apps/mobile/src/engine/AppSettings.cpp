#include "solar/mobile/engine/AppSettings.h"

#include "solar/core/JsonWriter.h"
#include "solar/mobile/engine/CredentialStore.h"

#include "Core/Json/Json.h"
#include "Network/Crypto/Base64.h"

#include <fstream>
#include <sstream>
#include <utility>

namespace solar::mobile {
namespace {

std::vector<std::string> stringList(const json::Value &object, const char *key) {
    std::vector<std::string> values;
    const auto *array = object.get(key);
    if (array == nullptr || !array->isArray()) {
        return values;
    }
    for (const auto &item : array->mArray) {
        if (item->isString()) {
            values.push_back(item->mString);
        }
    }
    return values;
}

std::string bytesField(const json::Value *object, const char *key) {
    const auto *value = object == nullptr ? nullptr : object->get(key);
    if (value == nullptr || !value->isString()) {
        return {};
    }
    std::string decoded;
    return Base64::decode(value->mString, decoded) ? decoded : std::string();
}

std::string bytesJson(const std::string &bytes) {
    return bytes.empty() ? std::string("null") : json_writer::quote(Base64::encode(bytes));
}

std::string listJson(const std::vector<std::string> &values) {
    return values.empty() ? std::string("null") : json_writer::stringArray(values);
}

}

AppSettings::AppSettings(std::filesystem::path path) : path_(std::move(path)) {
    load();
}

void AppSettings::load() {
    std::ifstream file(path_, std::ios::binary);
    if (!file) {
        return;
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    const auto root = json::parse(contents.str());
    if (root == nullptr || !root->isObject()) {
        return;
    }
    data_.customServers = stringList(*root, "CustomServers");
    data_.recentServers = stringList(*root, "RecentServers");
    data_.resourcePackPaths = stringList(*root, "ResourcePackPaths");
    const auto *skin = root->get("Skin");
    data_.skinData = bytesField(skin, "SkinData");
    data_.capeData = bytesField(skin, "CapeData");
    data_.geometryData = bytesField(skin, "GeometryData");
    if (const auto *version = skin ? skin->get("GeometryEngineVersion") : nullptr) {
        data_.skinGeometryVersion = version->string("0.0.0");
    }
    if (const auto *value = root->get("SkinArmSize")) {
        data_.skinArmSize = value->string();
    }
    if (const auto *value = root->get("DeviceProfile")) {
        data_.deviceProfile = value->string();
    }
}

std::string AppSettings::serialize(const SettingsData &data) const {
    const auto skin = json_writer::Object()
                          .raw("SkinData", bytesJson(data.skinData))
                          .raw("CapeData", bytesJson(data.capeData))
                          .raw("GeometryData", bytesJson(data.geometryData))
                          .string("GeometryEngineVersion", data.skinGeometryVersion)
                          .str();
    return json_writer::Object()
        .raw("CustomServers", listJson(data.customServers))
        .raw("RecentServers", listJson(data.recentServers))
        .raw("ResourcePackPaths", listJson(data.resourcePackPaths))
        .raw("Skin", skin)
        .string("SkinArmSize", data.skinArmSize)
        .string("DeviceProfile", data.deviceProfile)
        .str();
}

SettingsData AppSettings::snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return data_;
}

void AppSettings::update(const std::function<void(SettingsData &)> &change) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto updated = data_;
    change(updated);
    writeFileAtomically(path_, serialize(updated));
    data_ = std::move(updated);
}

}
