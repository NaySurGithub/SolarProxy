#pragma once

#include "solar/interface/module/Module.h"

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace solar {

struct ModuleDescriptor {
    std::function<std::unique_ptr<Module>()> create;
    std::unique_ptr<Module> prototype;

    const ModuleInfo &info() const;
};

class ModuleRegistry {
public:
    static ModuleRegistry &instance();

    void add(std::function<std::unique_ptr<Module>()> factory);
    const std::vector<ModuleDescriptor> &modules() const;
    const ModuleDescriptor *find(const std::string &idOrName) const;

private:
    void build() const;

    std::vector<std::function<std::unique_ptr<Module>()>> factories_;
    mutable std::vector<ModuleDescriptor> modules_;
    mutable std::once_flag built_;
};

template <class ModuleType> class ModuleRegistration {
public:
    ModuleRegistration() {
        ModuleRegistry::instance().add([] {
            return std::make_unique<ModuleType>();
        });
    }
};

}

#define SOLAR_REGISTRATION_CONCAT_INNER(left, right) left##right
#define SOLAR_REGISTRATION_CONCAT(left, right) SOLAR_REGISTRATION_CONCAT_INNER(left, right)

#define SOLAR_MODULE(ModuleType)                                                                                       \
    static const ::solar::ModuleRegistration<ModuleType> SOLAR_REGISTRATION_CONCAT(solarModuleRegistration,             \
                                                                                    __COUNTER__) {                     \
    }
