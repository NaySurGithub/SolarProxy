#include "solar/interface/form/MenuForm.h"

#include "solar/core/JsonWriter.h"
#include "solar/interface/form/FormTitle.h"

#include <utility>

namespace solar {

MenuForm::MenuForm(std::string title) : title_(formTitle(std::move(title))) {
}

MenuForm &MenuForm::body(const std::string &text) {
    body_ = text;
    return *this;
}

MenuForm &MenuForm::button(const std::string &text) {
    buttons_.push_back({text, {}});
    return *this;
}

MenuForm &MenuForm::button(const std::string &text, const std::string &imagePath) {
    buttons_.push_back({text, imagePath});
    return *this;
}

size_t MenuForm::size() const {
    return buttons_.size();
}

std::string MenuForm::json() const {
    std::string buttons = "[";
    for (size_t index = 0; index < buttons_.size(); ++index) {
        const auto &button = buttons_[index];
        json_writer::Object entry;
        entry.string("text", button.text);
        if (!button.imagePath.empty()) {
            entry.raw("image", json_writer::Object().string("type", "path").string("data", button.imagePath).str());
        }
        buttons += (index == 0 ? "" : ",") + entry.str();
    }
    buttons += "]";
    return json_writer::Object()
        .string("type", "form")
        .string("title", title_)
        .string("content", body_)
        .raw("buttons", buttons)
        .str();
}

}
