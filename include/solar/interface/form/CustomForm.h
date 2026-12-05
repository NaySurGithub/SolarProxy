#pragma once

#include "Core/Json/Json.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace solar {

using FormResponse = std::function<void(const json::Value *values)>;

class CustomForm {
public:
    explicit CustomForm(std::string title);

    CustomForm &label(const std::string &text);
    CustomForm &toggle(const std::string &text, bool value);
    CustomForm &slider(const std::string &text, double minimum, double maximum, double step, double value);
    CustomForm &dropdown(const std::string &text, const std::vector<std::string> &options, size_t selected);
    CustomForm &stepSlider(const std::string &text, const std::vector<std::string> &steps, size_t selected);
    CustomForm &input(const std::string &text, const std::string &placeholder, const std::string &value);

    std::string json() const;

private:
    std::string title_;
    std::vector<std::string> elements_;
};

}
