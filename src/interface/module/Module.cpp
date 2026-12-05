#include "solar/interface/module/Module.h"

#include <stdexcept>
#include <utility>

namespace solar {

std::string_view toString(ModuleCategory category) {
    switch (category) {
    case ModuleCategory::Combat:
        return "combat";
    case ModuleCategory::Movement:
        return "movement";
    case ModuleCategory::Player:
        return "player";
    case ModuleCategory::Visual:
        return "visual";
    case ModuleCategory::World:
        return "world";
    case ModuleCategory::Misc:
        return "misc";
    }
    return "misc";
}

PacketEvent::PacketEvent(PacketDirection direction, std::shared_ptr<Packet> packet, ModuleContext &context)
    : direction_(direction), packet_(std::move(packet)), context_(context) {
}

PacketDirection PacketEvent::direction() const {
    return direction_;
}

Packet &PacketEvent::packet() {
    return *packet_;
}

ModuleContext &PacketEvent::context() {
    return context_;
}

void PacketEvent::cancel() {
    cancelled_ = true;
}

bool PacketEvent::cancelled() const {
    return cancelled_;
}

void PacketEvent::markModified() {
    modified_ = true;
}

bool PacketEvent::modified() const {
    return modified_;
}

Module::Module(ModuleInfo info) : info_(std::move(info)) {
    if (info_.id.empty() || info_.name.empty()) {
        throw std::logic_error("A module needs an id and a name");
    }
    if (info_.description.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::logic_error("Module " + info_.id + " needs a description");
    }
}

const ModuleInfo &Module::info() const {
    return info_;
}

const std::vector<std::unique_ptr<SettingBase>> &Module::settings() const {
    return settings_;
}

SettingBase *Module::findSetting(const std::string &key) const {
    for (const auto &setting : settings_) {
        if (setting->key() == key) {
            return setting.get();
        }
    }
    return nullptr;
}

const std::vector<Module::Subscription> &Module::subscriptions() const {
    return subscriptions_;
}

void Module::onEnable(ModuleContext &) {
}

void Module::onDisable(ModuleContext &) {
}

void Module::onTick(ModuleContext &) {
}

void Module::onClickTick(ModuleContext &) {
}

void Module::onSettingsChanged(ModuleContext &) {
}

const std::string &Module::formIntro() const {
    return formIntro_;
}

bool Module::formShortcuts() const {
    return formShortcuts_;
}

const std::vector<std::string> &Module::usages() const {
    return usages_;
}

void Module::setUsages(std::vector<std::string> usages) {
    usages_ = std::move(usages);
}

void Module::setForm(std::string intro, bool shortcuts) {
    formIntro_ = std::move(intro);
    formShortcuts_ = shortcuts;
}

void Module::onDraw(ModuleContext &, ShapeCanvas &) {
}

bool Module::onCommand(ModuleContext &, const std::vector<std::string> &) {
    return false;
}

bool Module::onForm(ModuleContext &) {
    return false;
}

void Module::onAction(ModuleContext &, const std::string &) {
}

const std::vector<Module::FormAction> &Module::formActions() const {
    return formActions_;
}

void Module::addFormAction(std::string key, std::string label) {
    formActions_.push_back({std::move(key), std::move(label)});
}

template <class SettingType> SettingType &Module::add(std::unique_ptr<SettingType> setting) {
    if (findSetting(setting->key()) != nullptr) {
        throw std::logic_error("Module " + info_.id + " declares setting " + setting->key() + " twice");
    }
    auto &reference = *setting;
    settings_.push_back(std::move(setting));
    return reference;
}

ToggleSetting &Module::toggle(std::string key, std::string label, bool defaultValue) {
    return add(std::make_unique<ToggleSetting>(std::move(key), std::move(label), defaultValue));
}

IntegerSetting &Module::integer(std::string key, std::string label, int defaultValue, int minimum, int maximum) {
    return add(std::make_unique<IntegerSetting>(std::move(key), std::move(label), defaultValue, minimum, maximum));
}

DecimalSetting &Module::decimal(std::string key, std::string label, double defaultValue, double minimum,
                                double maximum, double step) {
    return add(
        std::make_unique<DecimalSetting>(std::move(key), std::move(label), defaultValue, minimum, maximum, step));
}

TextSetting &Module::text(std::string key, std::string label, std::string defaultValue, size_t maximumLength) {
    return add(std::make_unique<TextSetting>(std::move(key), std::move(label), std::move(defaultValue), maximumLength));
}

ChoiceSetting &Module::choice(std::string key, std::string label, std::vector<std::string> choices,
                              std::string defaultValue) {
    return add(std::make_unique<ChoiceSetting>(std::move(key), std::move(label), std::move(choices),
                                               std::move(defaultValue)));
}

std::string Module::arrayInfo() const {
    std::string info;
    for (const auto &key : infoKeys_) {
        const auto *setting = findSetting(key);
        if (setting == nullptr) continue;
        if (!info.empty()) info += infoSeparator_;
        info += setting->valueText();
    }
    return info.empty() ? info : info + infoSuffix_;
}

void Module::setArrayInfo(std::vector<std::string> keys, std::string separator, std::string suffix) {
    infoKeys_ = std::move(keys);
    infoSeparator_ = std::move(separator);
    infoSuffix_ = std::move(suffix);
}

}
