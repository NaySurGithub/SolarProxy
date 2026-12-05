#include "solar/interface/form/CustomForm.h"

#include "solar/core/JsonWriter.h"
#include "solar/interface/form/FormTitle.h"

#include <utility>

namespace solar {

CustomForm::CustomForm(std::string title) : title_(formTitle(std::move(title))) {
}

CustomForm &CustomForm::label(const std::string &text) {
    elements_.push_back(json_writer::Object().string("type", "label").string("text", text).str());
    return *this;
}

CustomForm &CustomForm::toggle(const std::string &text, bool value) {
    elements_.push_back(
        json_writer::Object().string("type", "toggle").string("text", text).boolean("default", value).str());
    return *this;
}

CustomForm &CustomForm::slider(const std::string &text, double minimum, double maximum, double step, double value) {
    elements_.push_back(json_writer::Object()
                            .string("type", "slider")
                            .string("text", text)
                            .number("min", minimum)
                            .number("max", maximum)
                            .number("step", step)
                            .number("default", value)
                            .str());
    return *this;
}

CustomForm &CustomForm::dropdown(const std::string &text, const std::vector<std::string> &options, size_t selected) {
    elements_.push_back(json_writer::Object()
                            .string("type", "dropdown")
                            .string("text", text)
                            .raw("options", json_writer::stringArray(options))
                            .number("default", static_cast<double>(selected))
                            .str());
    return *this;
}

CustomForm &CustomForm::stepSlider(const std::string &text, const std::vector<std::string> &steps, size_t selected) {
    elements_.push_back(json_writer::Object()
                            .string("type", "step_slider")
                            .string("text", text)
                            .raw("steps", json_writer::stringArray(steps))
                            .number("default", static_cast<double>(selected))
                            .str());
    return *this;
}

CustomForm &CustomForm::input(const std::string &text, const std::string &placeholder, const std::string &value) {
    elements_.push_back(json_writer::Object()
                            .string("type", "input")
                            .string("text", text)
                            .string("placeholder", placeholder)
                            .string("default", value)
                            .str());
    return *this;
}

std::string CustomForm::json() const {
    std::string content = "[";
    for (size_t index = 0; index < elements_.size(); ++index) {
        content += (index == 0 ? "" : ",") + elements_[index];
    }
    content += "]";
    return json_writer::Object().string("type", "custom_form").string("title", title_).raw("content", content).str();
}

}
