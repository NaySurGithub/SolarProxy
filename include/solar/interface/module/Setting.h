#pragma once

#include "Core/Json/Json.h"

#include <string>
#include <string_view>
#include <vector>

namespace solar {

class Inventory;

enum class SettingType { Toggle, Integer, Decimal, Text, Choice };

std::string_view toString(SettingType type);

class SettingBase {
public:
    SettingBase(std::string key, std::string label, SettingType type);
    virtual ~SettingBase() = default;

    SettingBase(const SettingBase &) = delete;
    SettingBase &operator=(const SettingBase &) = delete;

    const std::string &key() const;
    const std::string &label() const;
    const std::string &hint() const;
    const std::string &hintTitle() const;
    void setHint(std::string hint, std::string title = {});
    SettingType type() const;
    bool formHidden() const {
        return formHidden_;
    }
    void hideFromForm() {
        formHidden_ = true;
    }

    virtual double minimum() const;
    virtual double maximum() const;
    virtual double step() const;
    virtual std::vector<std::string> options() const;
    std::vector<std::string> optionLabels(const std::string &language) const;

    virtual std::string valueJson() const = 0;
    virtual std::string valueText() const = 0;
    virtual bool assignJson(const json::Value &value) = 0;
    virtual void assignText(const std::string &text) = 0;
    virtual void reset() = 0;

    std::string schemaJson() const;
    std::string schemaJson(const std::string &language) const;

private:
    std::string key_;
    std::string label_;
    std::string hint_;
    std::string hintTitle_;
    SettingType type_;
    bool formHidden_ = false;
};

class ToggleSetting final : public SettingBase {
public:
    ToggleSetting(std::string key, std::string label, bool defaultValue);

    bool value() const;
    void set(bool value);

    std::string valueJson() const override;
    std::string valueText() const override;
    bool assignJson(const json::Value &value) override;
    void assignText(const std::string &text) override;
    void reset() override;

private:
    bool default_;
    bool value_;
};

class IntegerSetting final : public SettingBase {
public:
    IntegerSetting(std::string key, std::string label, int defaultValue, int minimum, int maximum);

    int value() const;
    void set(int value);

    double minimum() const override;
    double maximum() const override;
    double step() const override;
    std::string valueJson() const override;
    std::string valueText() const override;
    bool assignJson(const json::Value &value) override;
    void assignText(const std::string &text) override;
    void reset() override;

private:
    int default_;
    int minimum_;
    int maximum_;
    int value_;
};

class DecimalSetting final : public SettingBase {
public:
    DecimalSetting(std::string key, std::string label, double defaultValue, double minimum, double maximum,
                   double step);

    double value() const;
    void set(double value);

    double minimum() const override;
    double maximum() const override;
    double step() const override;
    std::string valueJson() const override;
    std::string valueText() const override;
    bool assignJson(const json::Value &value) override;
    void assignText(const std::string &text) override;
    void reset() override;

private:
    double default_;
    double minimum_;
    double maximum_;
    double step_;
    double value_;
};

class TextSetting final : public SettingBase {
public:
    TextSetting(std::string key, std::string label, std::string defaultValue, size_t maximumLength);

    const std::string &value() const;
    void set(std::string value);
    void useInventoryItems();
    bool inventoryItems() const;
    void refreshInventoryItems(const Inventory &inventory);
    void setOptions(std::vector<std::string> options);
    std::vector<std::string> options() const override;

    double maximum() const override;
    std::string valueJson() const override;
    std::string valueText() const override;
    bool assignJson(const json::Value &value) override;
    void assignText(const std::string &text) override;
    void reset() override;

private:
    std::string default_;
    size_t maximumLength_;
    std::string value_;
    bool inventoryItems_ = false;
    std::vector<std::string> options_;
};

class ChoiceSetting final : public SettingBase {
public:
    ChoiceSetting(std::string key, std::string label, std::vector<std::string> choices, std::string defaultValue);

    const std::string &value() const;
    bool is(const std::string &choice) const;
    void set(const std::string &value);

    std::vector<std::string> options() const override;
    std::string valueJson() const override;
    std::string valueText() const override;
    bool assignJson(const json::Value &value) override;
    void assignText(const std::string &text) override;
    void reset() override;

private:
    const std::string *match(const std::string &value) const;

    std::vector<std::string> choices_;
    std::string default_;
    std::string value_;
};

}
