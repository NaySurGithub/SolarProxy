#pragma once

#include "solar/interface/module/ModuleConfig.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <memory>
#include <mutex>
#include <string>

namespace solar::mobile {

class ModuleStore {
public:
    explicit ModuleStore(std::shared_ptr<ModuleConfig> config);

    bool available() const;
    std::string modulesJson() const;
    void setEnabled(const std::string &id, bool enabled);
    std::string settingsJson(const std::string &id) const;
    void setSetting(const std::string &id, const std::string &key, const std::string &encoded);
    void setLanguage(const std::string &code);

private:
    const ModuleDescriptor &descriptor(const std::string &id) const;
    std::unique_ptr<Module> configuredInstance(const ModuleDescriptor &descriptor) const;

    std::string language() const;

    std::shared_ptr<ModuleConfig> config_;
    mutable std::mutex languageMutex_;
    std::string language_ = "en";
};

}
