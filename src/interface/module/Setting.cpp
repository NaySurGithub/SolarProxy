#include "solar/interface/module/Setting.h"

#include "solar/core/I18n.h"
#include "solar/core/JsonWriter.h"
#include "solar/game/world/Inventory.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

int parseInteger(const std::string &text) {
    int value = 0;
    const auto *end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (text.empty() || result.ec != std::errc{} || result.ptr != end) {
        throw std::invalid_argument("\"" + text + "\" is not a whole number");
    }
    return value;
}

double parseDecimal(const std::string &text) {
    char *end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || end == nullptr || *end != '\0' || !std::isfinite(value)) {
        throw std::invalid_argument("\"" + text + "\" is not a number");
    }
    return value;
}

}

std::string_view toString(SettingType type) {
    switch (type) {
    case SettingType::Toggle:
        return "bool";
    case SettingType::Integer:
        return "int";
    case SettingType::Decimal:
        return "float";
    case SettingType::Text:
        return "string";
    case SettingType::Choice:
        return "enum";
    }
    return "unknown";
}

SettingBase::SettingBase(std::string key, std::string label, SettingType type)
    : key_(std::move(key)), label_(std::move(label)), type_(type) {
}

const std::string &SettingBase::key() const {
    return key_;
}

const std::string &SettingBase::label() const {
    return label_;
}

const std::string &SettingBase::hint() const {
    return hint_;
}

const std::string &SettingBase::hintTitle() const {
    return hintTitle_.empty() ? label_ : hintTitle_;
}

void SettingBase::setHint(std::string hint, std::string title) {
    hint_ = std::move(hint);
    hintTitle_ = std::move(title);
}

SettingType SettingBase::type() const {
    return type_;
}

double SettingBase::minimum() const {
    return 0;
}

double SettingBase::maximum() const {
    return 0;
}

double SettingBase::step() const {
    return 0;
}

std::vector<std::string> SettingBase::options() const {
    return {};
}

std::vector<std::string> SettingBase::optionLabels(const std::string &language) const {
    auto labels = options();
    const auto *text = dynamic_cast<const TextSetting *>(this);
    for (auto &label : labels) {
        if (text != nullptr && text->inventoryItems() && label != "Automatic") {
            const auto colon = label.find(':');
            const auto prefix = colon == std::string::npos ? std::string() : label.substr(0, colon);
            if (colon != std::string::npos) {
                label.erase(0, colon + 1);
            }
            bool upper = true;
            for (auto &character : label) {
                if (character == '_') {
                    character = ' ';
                    upper = true;
                } else if (upper) {
                    character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
                    upper = false;
                }
            }
            if (!prefix.empty() && prefix != "minecraft") {
                label += " (" + prefix + ")";
            }
        } else {
            label = i18n::translate(language, label);
        }
    }
    return labels;
}

std::string SettingBase::schemaJson() const {
    return schemaJson("en");
}

std::string SettingBase::schemaJson(const std::string &language) const {
    const auto stored = options();
    const auto labels = optionLabels(language);
    const auto *text = dynamic_cast<const TextSetting *>(this);
    const bool inventoryItems = text != nullptr && text->inventoryItems();
    json_writer::Object schema;
    schema.string("key", key_)
        .string("name", i18n::translate(language, label_))
        .string("type", inventoryItems ? "enum" : std::string(toString(type_)))
        .raw("value", valueJson())
        .number("min", minimum())
        .number("max", maximum())
        .number("step", step())
        .raw("options", json_writer::stringArray(stored))
        .raw("optionLabels", json_writer::stringArray(labels))
        .boolean("hidden", formHidden_);
    if (inventoryItems) {
        schema.string("control", "step_slider");
    }
    if (!hint_.empty()) {
        schema.string("hint", i18n::translate(language, hint_));
        schema.string("hintTitle", i18n::translate(language, hintTitle_));
    }
    return schema.str();
}

ToggleSetting::ToggleSetting(std::string key, std::string label, bool defaultValue)
    : SettingBase(std::move(key), std::move(label), SettingType::Toggle), default_(defaultValue), value_(defaultValue) {
}

bool ToggleSetting::value() const {
    return value_;
}

void ToggleSetting::set(bool value) {
    value_ = value;
}

std::string ToggleSetting::valueJson() const {
    return json_writer::boolean(value_);
}

std::string ToggleSetting::valueText() const {
    return value_ ? "on" : "off";
}

bool ToggleSetting::assignJson(const json::Value &value) {
    if (value.mType != json::Value::Type::Boolean) {
        return false;
    }
    value_ = value.mBoolean;
    return true;
}

void ToggleSetting::assignText(const std::string &text) {
    const auto normalized = lower(text);
    if (normalized == "on" || normalized == "true" || normalized == "yes" || normalized == "1") {
        value_ = true;
    } else if (normalized == "off" || normalized == "false" || normalized == "no" || normalized == "0") {
        value_ = false;
    } else if (normalized == "toggle") {
        value_ = !value_;
    } else {
        throw std::invalid_argument("Use on, off or toggle");
    }
}

void ToggleSetting::reset() {
    value_ = default_;
}

IntegerSetting::IntegerSetting(std::string key, std::string label, int defaultValue, int minimum, int maximum)
    : SettingBase(std::move(key), std::move(label), SettingType::Integer),
      default_(std::clamp(defaultValue, minimum, maximum)), minimum_(minimum), maximum_(maximum), value_(default_) {
}

int IntegerSetting::value() const {
    return value_;
}

void IntegerSetting::set(int value) {
    if (value < minimum_ || value > maximum_) {
        throw std::invalid_argument(label() + " must be between " + std::to_string(minimum_) + " and " +
                                    std::to_string(maximum_));
    }
    value_ = value;
}

double IntegerSetting::minimum() const {
    return minimum_;
}

double IntegerSetting::maximum() const {
    return maximum_;
}

double IntegerSetting::step() const {
    return 1;
}

std::string IntegerSetting::valueJson() const {
    return std::to_string(value_);
}

std::string IntegerSetting::valueText() const {
    return std::to_string(value_);
}

bool IntegerSetting::assignJson(const json::Value &value) {
    if (!value.isNumber() || value.mNumber != std::floor(value.mNumber) || value.mNumber < minimum_ ||
        value.mNumber > maximum_) {
        return false;
    }
    value_ = static_cast<int>(value.mNumber);
    return true;
}

void IntegerSetting::assignText(const std::string &text) {
    set(parseInteger(text));
}

void IntegerSetting::reset() {
    value_ = default_;
}

DecimalSetting::DecimalSetting(std::string key, std::string label, double defaultValue, double minimum, double maximum,
                               double step)
    : SettingBase(std::move(key), std::move(label), SettingType::Decimal),
      default_(std::clamp(defaultValue, minimum, maximum)), minimum_(minimum), maximum_(maximum), step_(step),
      value_(default_) {
}

double DecimalSetting::value() const {
    return value_;
}

void DecimalSetting::set(double value) {
    if (!std::isfinite(value) || value < minimum_ || value > maximum_) {
        throw std::invalid_argument(label() + " must be between " + json_writer::number(minimum_) + " and " +
                                    json_writer::number(maximum_));
    }
    value_ = value;
}

double DecimalSetting::minimum() const {
    return minimum_;
}

double DecimalSetting::maximum() const {
    return maximum_;
}

double DecimalSetting::step() const {
    return step_;
}

std::string DecimalSetting::valueJson() const {
    return json_writer::number(value_);
}

std::string DecimalSetting::valueText() const {
    return json_writer::number(value_);
}

bool DecimalSetting::assignJson(const json::Value &value) {
    if (!value.isNumber() || value.mNumber < minimum_ || value.mNumber > maximum_) {
        return false;
    }
    value_ = value.mNumber;
    return true;
}

void DecimalSetting::assignText(const std::string &text) {
    set(parseDecimal(text));
}

void DecimalSetting::reset() {
    value_ = default_;
}

TextSetting::TextSetting(std::string key, std::string label, std::string defaultValue, size_t maximumLength)
    : SettingBase(std::move(key), std::move(label), SettingType::Text), default_(std::move(defaultValue)),
      maximumLength_(maximumLength), value_(default_) {
}

const std::string &TextSetting::value() const {
    return value_;
}

void TextSetting::set(std::string value) {
    if (value.size() > maximumLength_) {
        throw std::invalid_argument(label() + " is limited to " + std::to_string(maximumLength_) + " characters");
    }
    value_ = std::move(value);
}

void TextSetting::useInventoryItems() {
    inventoryItems_ = true;
    options_ = {"Automatic"};
}

bool TextSetting::inventoryItems() const {
    return inventoryItems_;
}

void TextSetting::refreshInventoryItems(const Inventory &inventory) {
    std::vector<std::string> items;
    for (int slot = 0; slot < Inventory::kInventorySize; ++slot) {
        const auto &item = inventory.item({ContainerKind::Inventory, slot});
        if (!item.isAir() && item.mCount > 0) {
            const auto identifier = itemIdentifier(item);
            if (!identifier.empty()) {
                items.push_back(identifier);
            }
        }
    }
    std::sort(items.begin(), items.end());
    items.erase(std::unique(items.begin(), items.end()), items.end());
    items.insert(items.begin(), "Automatic");
    setOptions(std::move(items));
}

void TextSetting::setOptions(std::vector<std::string> options) {
    options_ = std::move(options);
}

std::vector<std::string> TextSetting::options() const {
    auto result = options_;
    if (inventoryItems_ && std::find(result.begin(), result.end(), value_) == result.end()) {
        result.push_back(value_);
    }
    return result;
}

double TextSetting::maximum() const {
    return static_cast<double>(maximumLength_);
}

std::string TextSetting::valueJson() const {
    return json_writer::quote(value_);
}

std::string TextSetting::valueText() const {
    return value_;
}

bool TextSetting::assignJson(const json::Value &value) {
    if (!value.isString() || value.mString.size() > maximumLength_) {
        return false;
    }
    value_ = value.mString;
    return true;
}

void TextSetting::assignText(const std::string &text) {
    set(text);
}

void TextSetting::reset() {
    value_ = default_;
}

ChoiceSetting::ChoiceSetting(std::string key, std::string label, std::vector<std::string> choices,
                             std::string defaultValue)
    : SettingBase(std::move(key), std::move(label), SettingType::Choice), choices_(std::move(choices)),
      default_(std::move(defaultValue)), value_(default_) {
    if (choices_.empty() || match(default_) == nullptr) {
        throw std::logic_error("Choice setting " + this->key() + " needs its default among its choices");
    }
}

const std::string *ChoiceSetting::match(const std::string &value) const {
    const auto normalized = lower(value);
    for (const auto &choice : choices_) {
        if (lower(choice) == normalized) {
            return &choice;
        }
    }
    return nullptr;
}

const std::string &ChoiceSetting::value() const {
    return value_;
}

bool ChoiceSetting::is(const std::string &choice) const {
    return lower(value_) == lower(choice);
}

void ChoiceSetting::set(const std::string &value) {
    const auto *choice = match(value);
    if (choice == nullptr) {
        std::string list;
        for (const auto &option : choices_) {
            list += (list.empty() ? "" : ", ") + option;
        }
        throw std::invalid_argument(label() + " must be one of: " + list);
    }
    value_ = *choice;
}

std::vector<std::string> ChoiceSetting::options() const {
    return choices_;
}

std::string ChoiceSetting::valueJson() const {
    return json_writer::quote(value_);
}

std::string ChoiceSetting::valueText() const {
    return value_;
}

bool ChoiceSetting::assignJson(const json::Value &value) {
    if (!value.isString() || match(value.mString) == nullptr) {
        return false;
    }
    value_ = *match(value.mString);
    return true;
}

void ChoiceSetting::assignText(const std::string &text) {
    set(text);
}

void ChoiceSetting::reset() {
    value_ = default_;
}

}
