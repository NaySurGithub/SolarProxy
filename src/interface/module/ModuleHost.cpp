#include "solar/interface/module/ModuleHost.h"

#include "solar/game/world/Inventory.h"
#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace solar {
namespace {

constexpr std::string_view kLogCategory = "modules";

std::vector<std::string> settingsSnapshot(const Module &module) {
    std::vector<std::string> values;
    values.reserve(module.settings().size());
    for (const auto &setting : module.settings()) {
        values.push_back(setting->valueJson());
    }
    return values;
}

}

ModuleHost::ModuleHost(ModuleContext &context, std::shared_ptr<ModuleConfig> config, const Logger &logger,
                       bool premiumEnforced, const std::vector<std::string> &lockedModules)
    : context_(context), config_(std::move(config)), logger_(logger), premiumEnforced_(premiumEnforced),
      premiumLockedModules_(lockedModules.begin(), lockedModules.end()) {
    for (const auto &descriptor : ModuleRegistry::instance().modules()) {
        instances_.push_back({descriptor.create(), false});
    }
    synchronize();
}

ModuleHost::~ModuleHost() {
    shutdown();
}

ModuleConfig &ModuleHost::config() {
    return *config_;
}

bool ModuleHost::wants(PacketDirection direction, MinecraftPacketIds id) const {
    return index_.find({direction, id}) != index_.end();
}

bool ModuleHost::wantsLate(PacketDirection direction, MinecraftPacketIds id) const {
    return lateIndex_.find({direction, id}) != lateIndex_.end();
}

void ModuleHost::dispatchLate(PacketEvent &event) {
    const auto found = lateIndex_.find({event.direction(), event.packet().getId()});
    if (found == lateIndex_.end()) {
        return;
    }
    for (const auto *subscription : found->second) {
        try {
            subscription->handler(event);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, std::string("Module packet handler failed: ") + error.what());
        }
    }
}

void ModuleHost::dispatch(PacketEvent &event) {
    const auto found = index_.find({event.direction(), event.packet().getId()});
    if (found == index_.end()) {
        return;
    }
    for (const auto *subscription : found->second) {
        try {
            subscription->handler(event);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, std::string("Module packet handler failed: ") + error.what());
        }
        if (event.cancelled()) {
            return;
        }
    }
}

void ModuleHost::tick() {
    synchronize();
    refreshSettingOptions();
    for (auto &instance : instances_) {
        if (!instance.enabled) {
            continue;
        }
        try {
            instance.module->onTick(context_);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, instance.module->info().id + " tick failed: " + error.what());
        }
    }
}

void ModuleHost::refreshSettingOptions() {
    for (auto &instance : instances_) {
        for (const auto &setting : instance.module->settings()) {
            auto *text = dynamic_cast<TextSetting *>(setting.get());
            if (text != nullptr && text->inventoryItems()) {
                text->refreshInventoryItems(context_.inventory());
                config_->setSettingOptions(instance.module->info().id, text->key(), text->options());
            }
        }
    }
}

void ModuleHost::clickTick() {
    for (auto &instance : instances_) {
        if (!instance.enabled) {
            continue;
        }
        try {
            instance.module->onClickTick(context_);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, instance.module->info().id + " click tick failed: " + error.what());
        }
    }
}

void ModuleHost::draw(ShapeCanvas &canvas) {
    for (auto &instance : instances_) {
        if (!instance.enabled) {
            continue;
        }
        canvas.setScope(instance.module->info().id + ":");
        try {
            instance.module->onDraw(context_, canvas);
        } catch (const std::exception &error) {
            logger_.error(kLogCategory, instance.module->info().id + " draw failed: " + error.what());
        }
    }
}

void ModuleHost::shutdown() {
    for (auto &instance : instances_) {
        if (instance.enabled) {
            changeState(instance, false);
        }
    }
    index_.clear();
}

Module *ModuleHost::find(const std::string &idOrName) {
    const auto *descriptor = ModuleRegistry::instance().find(idOrName);
    if (descriptor == nullptr) {
        return nullptr;
    }
    for (auto &instance : instances_) {
        if (instance.module->info().id == descriptor->info().id) {
            return instance.module.get();
        }
    }
    return nullptr;
}

bool ModuleHost::isEnabled(const Module &module) const {
    for (const auto &instance : instances_) {
        if (instance.module.get() == &module) {
            return instance.enabled;
        }
    }
    return false;
}

bool ModuleHost::requiresPremium(const Module &module) const {
    return premiumEnforced_ && premiumLockedModules_.find(module.info().id) != premiumLockedModules_.end();
}

void ModuleHost::setPremiumLocks(bool enforced, const std::vector<std::string> &lockedModules) {
    premiumEnforced_ = enforced;
    premiumLockedModules_ = std::set<std::string>(lockedModules.begin(), lockedModules.end());
    revision_ = UINT64_MAX;
    synchronize();
}

bool ModuleHost::setEnabled(Module &module, bool enabled) {
    if (enabled && requiresPremium(module)) {
        context_.message(chat::failure(tr(context_, "This module requires Solar Premium.")));
        return false;
    }
    config_->setEnabled(module.info().id, enabled);
    synchronize();
    return true;
}

void ModuleHost::setSetting(Module &module, SettingBase &setting, const std::string &text) {
    const auto previous = json::parse(setting.valueJson());
    setting.assignText(text);
    const auto updated = setting.valueJson();
    setting.assignJson(*previous);
    config_->setSetting(module.info().id, setting.key(), updated);
    synchronize();
}

bool ModuleHost::setSettingValue(Module &module, SettingBase &setting, const json::Value &value) {
    const auto previous = json::parse(setting.valueJson());
    if (!setting.assignJson(value)) {
        return false;
    }
    const auto updated = setting.valueJson();
    setting.assignJson(*previous);
    config_->setSetting(module.info().id, setting.key(), updated);
    synchronize();
    return true;
}

std::vector<Module *> ModuleHost::modules() {
    std::vector<Module *> result;
    result.reserve(instances_.size());
    for (auto &instance : instances_) {
        result.push_back(instance.module.get());
    }
    return result;
}

void ModuleHost::applySettings(Instance &instance) {
    const auto &id = instance.module->info().id;
    for (const auto &setting : instance.module->settings()) {
        const auto stored = config_->setting(id, setting->key());
        if (!stored) {
            setting->reset();
            continue;
        }
        const auto value = json::parse(*stored);
        if (value == nullptr || !setting->assignJson(*value)) {
            setting->reset();
            logger_.warning(kLogCategory, "Ignored invalid value for " + id + "." + setting->key());
        }
    }
}

void ModuleHost::changeState(Instance &instance, bool enabled) {
    instance.enabled = enabled;
    try {
        if (enabled) {
            instance.module->onEnable(context_);
        } else {
            instance.module->onDisable(context_);
        }
    } catch (const std::exception &error) {
        logger_.error(kLogCategory, instance.module->info().id + " failed to change state: " + error.what());
    }
}

void ModuleHost::synchronize() {
    const auto revision = config_->revision();
    if (revision == revision_) {
        return;
    }
    revision_ = revision;
    for (auto &instance : instances_) {
        const auto before = settingsSnapshot(*instance.module);
        applySettings(instance);
        const auto &info = instance.module->info();
        const bool configured = config_->enabled(info.id).value_or(info.enabledByDefault);
        const bool desired = configured && !requiresPremium(*instance.module);
        if (desired != instance.enabled) {
            changeState(instance, desired);
        } else if (instance.enabled && settingsSnapshot(*instance.module) != before) {
            try {
                instance.module->onSettingsChanged(context_);
            } catch (const std::exception &error) {
                logger_.error(kLogCategory, info.id + " failed to apply settings: " + error.what());
            }
        }
    }
    rebuildIndex();
}

void ModuleHost::rebuildIndex() {
    index_.clear();
    lateIndex_.clear();
    for (const auto &instance : instances_) {
        if (!instance.enabled) {
            continue;
        }
        for (const auto &subscription : instance.module->subscriptions()) {
            auto &target = subscription.late ? lateIndex_ : index_;
            target[{subscription.direction, subscription.id}].push_back(&subscription);
        }
    }
}

}
