#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace solar {

using MenuResponse = std::function<void(size_t button)>;

class MenuForm {
public:
    explicit MenuForm(std::string title);

    MenuForm &body(const std::string &text);
    MenuForm &button(const std::string &text);
    MenuForm &button(const std::string &text, const std::string &imagePath);

    size_t size() const;
    std::string json() const;

private:
    std::string title_;
    std::string body_;
    struct Button {
        std::string text;
        std::string imagePath;
    };
    std::vector<Button> buttons_;
};

}
