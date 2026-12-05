#include "solar/interface/module/ModuleRegistry.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

std::string normalized(const std::string &value) {
    std::string result;
    for (const unsigned char character : value) {
        if (std::isalnum(character)) {
            result += static_cast<char>(std::tolower(character));
        }
    }
    return result;
}

}

const ModuleInfo &ModuleDescriptor::info() const {
    return prototype->info();
}

ModuleRegistry &ModuleRegistry::instance() {
    static ModuleRegistry registry;
    return registry;
}

void ModuleRegistry::add(std::function<std::unique_ptr<Module>()> factory) {
    factories_.push_back(std::move(factory));
}

void ModuleRegistry::build() const {
    std::call_once(built_, [this] {
        for (const auto &factory : factories_) {
            auto prototype = factory();
            const auto key = normalized(prototype->info().id);
            for (const auto &existing : modules_) {
                if (normalized(existing.info().id) == key ||
                    normalized(existing.info().name) == normalized(prototype->info().name)) {
                    throw std::logic_error("Module " + prototype->info().id + " is registered twice");
                }
            }
            modules_.push_back({factory, std::move(prototype)});
        }
        std::sort(modules_.begin(), modules_.end(), [](const ModuleDescriptor &left, const ModuleDescriptor &right) {
            return left.info().id < right.info().id;
        });
    });
}

const std::vector<ModuleDescriptor> &ModuleRegistry::modules() const {
    build();
    return modules_;
}

const ModuleDescriptor *ModuleRegistry::find(const std::string &idOrName) const {
    build();
    const auto key = normalized(idOrName);
    for (const auto &descriptor : modules_) {
        if (normalized(descriptor.info().id) == key || normalized(descriptor.info().name) == key) {
            return &descriptor;
        }
    }
    for (const auto &descriptor : modules_) {
        for (const auto &alias : descriptor.info().aliases) {
            if (normalized(alias) == key) {
                return &descriptor;
            }
        }
    }
    return nullptr;
}

}
