#include "solar/core/ChatStyle.h"

#include "solar/core/I18n.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <map>

namespace solar::chat {
namespace {

constexpr const char *kSection = "\xC2\xA7";
constexpr char kDefaultAccent = '6';

std::atomic<char> accentCode{kDefaultAccent};

const std::map<std::string, char> kColorNames = {
    {"black", '0'},       {"dark_blue", '1'},   {"dark blue", '1'},   {"dark_green", '2'},   {"dark green", '2'},
    {"aqua", '3'},        {"dark_aqua", '3'},   {"dark aqua", '3'},   {"dark_red", '4'},     {"dark red", '4'},
    {"purple", '5'},      {"dark_purple", '5'}, {"dark purple", '5'}, {"orange", '6'},       {"gold", '6'},
    {"yellow", '6'},      {"gray", '7'},        {"grey", '7'},        {"dark_gray", '8'},    {"dark_grey", '8'},
    {"dark gray", '8'},   {"dark grey", '8'},   {"blue", '9'},        {"green", 'a'},        {"cyan", 'b'},
    {"light_aqua", 'b'},  {"light aqua", 'b'},  {"red", 'c'},         {"pink", 'd'},         {"light_purple", 'd'},
    {"light purple", 'd'}, {"white", 'f'},
};

}

std::string code(char value) {
    return std::string(kSection) + value;
}

std::string accent() {
    return code(accentCode.load());
}

void setAccent(char value) {
    accentCode.store(value);
}

std::optional<char> colorCodeForName(const std::string &name) {
    std::string normalized;
    for (const unsigned char character : name) {
        normalized += static_cast<char>(std::tolower(character));
    }
    const auto first = normalized.find_first_not_of(' ');
    const auto last = normalized.find_last_not_of(' ');
    if (first == std::string::npos) {
        return std::nullopt;
    }
    const auto found = kColorNames.find(normalized.substr(first, last - first + 1));
    if (found == kColorNames.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::string white() {
    return code('f');
}

std::string gray() {
    return code('7');
}

std::string green() {
    return code('a');
}

std::string red() {
    return code('c');
}

std::string reset() {
    return code('r');
}

std::string prefixed(const std::string &text) {
    return white() + "[" + accent() + "Solar" + white() + "]" + reset() + " " + text;
}

std::string success(const std::string &text) {
    return green() + text;
}

std::string failure(const std::string &text) {
    return red() + text;
}

std::string info(const std::string &text) {
    return gray() + text;
}

std::string highlight(const std::string &value) {
    return accent() + value;
}

std::string decimal(double value, int precision) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
    return buffer;
}

std::string moduleEnabled(const std::string &name, const std::string &language) {
    return green() + i18n::format(i18n::translate(language, "{0} has been enabled."), {name});
}

std::string moduleDisabled(const std::string &name, const std::string &language) {
    return red() + i18n::format(i18n::translate(language, "{0} has been disabled."), {name});
}

std::string settingChanged(const std::string &label, const std::string &value, const std::string &language) {
    return accent() + i18n::format(i18n::translate(language, "{0} has been set to {1}!"),
                                   {i18n::translate(language, label), accent() + value + accent()});
}

std::string settingsUpdated(const std::string &name, const std::string &language) {
    return green() + i18n::format(i18n::translate(language, "{0} settings updated!"), {name});
}

}
