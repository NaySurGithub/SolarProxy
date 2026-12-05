#include "solar/interface/module/ModuleForm.h"

#include "solar/core/ChatStyle.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <string>

namespace solar {
namespace {

const std::string kTitle = "Solar";
constexpr size_t kLeadingElements = 2;

size_t selectedIndex(const SettingBase &setting) {
    const auto options = setting.options();
    const auto found = std::find(options.begin(), options.end(), setting.valueText());
    return found == options.end() ? 0 : static_cast<size_t>(found - options.begin());
}

std::vector<std::string> optionLabels(const ModuleContext &context, const SettingBase &setting) {
    return setting.optionLabels(context.language());
}

void addControl(const ModuleContext &context, CustomForm &form, const SettingBase &setting, bool stepChoices) {
    const auto label = tr(context, setting.label());
    switch (setting.type()) {
    case SettingType::Toggle:
        form.toggle(label, setting.valueText() == "on");
        return;
    case SettingType::Integer:
        form.slider(label, setting.minimum(), setting.maximum(), 1, std::stod(setting.valueText()));
        return;
    case SettingType::Decimal:
        form.slider(label, setting.minimum(), setting.maximum(), setting.step() > 0 ? setting.step() : 0.1,
                    std::stod(setting.valueText()));
        return;
    case SettingType::Text:
        if (!setting.options().empty()) {
            form.stepSlider(label, optionLabels(context, setting), selectedIndex(setting));
        } else {
            form.input(label, label, setting.valueText());
        }
        return;
    case SettingType::Choice:
        if (stepChoices) {
            form.stepSlider(label, optionLabels(context, setting), selectedIndex(setting));
        } else {
            form.dropdown(label, optionLabels(context, setting), selectedIndex(setting));
        }
        return;
    }
}

std::unique_ptr<json::Value> responseValue(const SettingBase &setting, const json::Value &answer,
                                           const std::vector<std::string> &options) {
    switch (setting.type()) {
    case SettingType::Toggle:
        return answer.mType == json::Value::Type::Boolean ? json::Value::ofBoolean(answer.mBoolean) : nullptr;
    case SettingType::Integer:
        return answer.isNumber() ? json::Value::ofInteger(static_cast<int64_t>(std::llround(answer.mNumber))) : nullptr;
    case SettingType::Decimal:
        return answer.isNumber() ? json::Value::ofNumber(answer.mNumber) : nullptr;
    case SettingType::Text:
        if (options.empty()) {
            return answer.isString() ? json::Value::ofString(answer.mString) : nullptr;
        }
        [[fallthrough]];
    case SettingType::Choice: {
        if (!answer.isNumber() || !std::isfinite(answer.mNumber) || std::floor(answer.mNumber) != answer.mNumber ||
            answer.mNumber < 0 || answer.mNumber >= static_cast<double>(options.size())) {
            return nullptr;
        }
        return json::Value::ofString(options[static_cast<size_t>(answer.mNumber)]);
    }
    }
    return nullptr;
}

std::string applyResponse(ModuleContext &context, ModuleHost &host, const std::string &moduleId,
                          const json::Value &values, const std::map<std::string, std::vector<std::string>> &options) {
    auto *module = host.find(moduleId);
    if (module == nullptr) {
        return {};
    }
    std::vector<SettingBase *> settings;
    for (const auto &setting : module->settings()) {
        if (!setting->formHidden()) {
            settings.push_back(setting.get());
        }
    }
    const auto &actions = module->formActions();
    const size_t expected = kLeadingElements + settings.size() + actions.size();
    size_t offset = 0;
    if (values.mArray.size() == expected) {
        offset = 1;
    } else if (values.mArray.size() != expected - 1) {
        context.message(
            chat::failure(trf(context, "The form answer does not match {0}'s settings.", {module->info().name})));
        return {};
    }
    std::string rejected;
    for (size_t index = 0; index < settings.size(); ++index) {
        auto &setting = *settings[index];
        const auto value = responseValue(setting, *values.mArray[offset + 1 + index], options.at(setting.key()));
        if (value == nullptr || !host.setSettingValue(*module, setting, *value)) {
            rejected += (rejected.empty() ? "" : ", ") + tr(context, setting.label());
        }
    }
    const auto &toggle = *values.mArray[offset];
    const bool wasEnabled = host.isEnabled(*module);
    const bool enabled = toggle.mType == json::Value::Type::Boolean ? toggle.mBoolean : wasEnabled;
    if (enabled != wasEnabled) {
        if (!host.setEnabled(*module, enabled)) return {};
        context.message(enabled ? chat::moduleEnabled(module->info().name, context.language())
                                : chat::moduleDisabled(module->info().name, context.language()));
    } else {
        context.message(chat::settingsUpdated(module->info().name, context.language()));
    }
    if (!rejected.empty()) {
        context.message(chat::failure(trf(context, "Invalid value for {0}.", {rejected})));
    }
    for (size_t index = 0; index < actions.size(); ++index) {
        const auto &answer = *values.mArray[offset + 1 + settings.size() + index];
        if (answer.mType == json::Value::Type::Boolean && answer.mBoolean) {
            return actions[index].key;
        }
    }
    return {};
}

}

void showModuleForm(ModuleContext &context, ModuleHost &host, Module &module, const std::string &commandPrefix,
                    std::function<void()> onClosed, const std::string &title) {
    host.refreshSettingOptions();
    const auto &info = module.info();
    std::string command = info.name;
    std::transform(command.begin(), command.end(), command.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    std::vector<std::string> lines;
    if (!module.formIntro().empty()) {
        lines.push_back(tr(context, module.formIntro()));
    }
    if (host.requiresPremium(module)) {
        lines.push_back(chat::failure(tr(context, "This module requires Solar Premium.")));
    }
    if (module.formShortcuts()) {
        lines.push_back(chat::code('q') + tr(context, "Shortcuts:") + " " + chat::code('p') + commandPrefix + command +
                        " on, " + commandPrefix + command + " off");
    }
    for (const auto &setting : module.settings()) {
        if (!setting->formHidden() && !setting->hint().empty()) {
            lines.push_back(chat::gray() + "- " + chat::code('6') + tr(context, setting->hintTitle()) + chat::gray() +
                            ": " + tr(context, setting->hint()));
        }
    }
    CustomForm form(title.empty() ? kTitle : title);
    if (!lines.empty() && title.empty()) {
        std::string header;
        for (const auto &line : lines) {
            header += (header.empty() ? "" : "\n") + line;
        }
        form.label(header);
    }
    form.toggle(tr(context, "Enabled"), host.isEnabled(module));
    std::map<std::string, std::vector<std::string>> options;
    for (const auto &setting : module.settings()) {
        if (!setting->formHidden()) {
            options.emplace(setting->key(), setting->options());
            addControl(context, form, *setting, !title.empty());
        }
    }
    for (const auto &action : module.formActions()) {
        form.toggle(chat::code('6') + tr(context, action.label), false);
    }
    context.showForm(form, [&context, &host, moduleId = info.id, options = std::move(options),
                            onClosed = std::move(onClosed)](const json::Value *values) {
        std::string action;
        if (values != nullptr && values->isArray()) {
            action = applyResponse(context, host, moduleId, *values, options);
        }
        if (auto *module = host.find(moduleId); module != nullptr && !action.empty()) {
            module->onAction(context, action);
        } else if (onClosed) {
            onClosed();
        }
    });
}

}
