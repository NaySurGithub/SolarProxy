#include "solar/mobile/engine/ModuleStore.h"

#include "solar/core/I18n.h"
#include "solar/core/JsonWriter.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <stdexcept>
#include <utility>
#include <vector>

namespace solar::mobile {

ModuleStore::ModuleStore(std::shared_ptr<ModuleConfig> config) : config_(std::move(config)) {
}

bool ModuleStore::available() const {
    return !ModuleRegistry::instance().modules().empty();
}

const ModuleDescriptor &ModuleStore::descriptor(const std::string &id) const {
    for (const auto &entry : ModuleRegistry::instance().modules()) {
        if (entry.info().id == id) {
            return entry;
        }
    }
    throw std::invalid_argument("set module: unknown module \"" + id + "\"");
}

std::unique_ptr<Module> ModuleStore::configuredInstance(const ModuleDescriptor &entry) const {
    auto module = entry.create();
    for (const auto &setting : module->settings()) {
        const auto stored = config_->setting(entry.info().id, setting->key());
        const auto value = stored ? json::parse(*stored) : nullptr;
        if (value == nullptr || !setting->assignJson(*value)) {
            setting->reset();
        }
        auto *text = dynamic_cast<TextSetting *>(setting.get());
        if (text != nullptr && text->inventoryItems()) {
            const auto options = config_->settingOptions(entry.info().id, text->key());
            if (!options.empty()) {
                text->setOptions(options);
            }
        }
    }
    return module;
}

void ModuleStore::setLanguage(const std::string &code) {
    std::lock_guard<std::mutex> lock(languageMutex_);
    language_ = i18n::normalize(code);
}

std::string ModuleStore::language() const {
    std::lock_guard<std::mutex> lock(languageMutex_);
    return language_;
}

std::string ModuleStore::modulesJson() const {
    const auto language = this->language();
    std::vector<std::pair<std::string, std::string>> entries;
    for (const auto &entry : ModuleRegistry::instance().modules()) {
        const auto &info = entry.info();
        const bool enabled = config_->enabled(info.id).value_or(info.enabledByDefault);
        entries.emplace_back(info.name, json_writer::Object()
                                            .string("id", info.id)
                                            .string("name", info.name)
                                            .boolean("enabled", enabled)
                                            .string("category", std::string(toString(info.category)))
                                            .string("description", i18n::translate(language, info.description))
                                            .str());
    }
    std::sort(entries.begin(), entries.end());
    std::string result = "[";
    for (size_t index = 0; index < entries.size(); ++index) {
        result += (index == 0 ? "" : ",") + entries[index].second;
    }
    return result + "]";
}

void ModuleStore::setEnabled(const std::string &id, bool enabled) {
    config_->setEnabled(descriptor(id).info().id, enabled);
}

std::string ModuleStore::settingsJson(const std::string &id) const {
    const ModuleDescriptor *entry = nullptr;
    try {
        entry = &descriptor(id);
    } catch (const std::invalid_argument &) {
        return "[]";
    }
    const auto module = configuredInstance(*entry);
    const auto language = this->language();
    std::string result = "[";
    bool first = true;
    for (const auto &setting : module->settings()) {
        result += (first ? "" : ",") + setting->schemaJson(language);
        first = false;
    }
    return result + "]";
}

void ModuleStore::setSetting(const std::string &id, const std::string &key, const std::string &encoded) {
    const auto &entry = descriptor(id);
    const auto module = configuredInstance(entry);
    auto *setting = module->findSetting(key);
    if (setting == nullptr) {
        throw std::invalid_argument("set module setting: unknown setting \"" + key + "\"");
    }
    const auto value = json::parse(encoded);
    if (value == nullptr || !setting->assignJson(*value)) {
        throw std::invalid_argument("set module setting: invalid value for \"" + key + "\"");
    }
    config_->setSetting(entry.info().id, setting->key(), setting->valueJson());
}

}
