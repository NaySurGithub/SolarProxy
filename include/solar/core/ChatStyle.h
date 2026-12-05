#pragma once

#include <optional>
#include <string>

namespace solar::chat {

std::string code(char value);

std::string accent();
void setAccent(char value);
std::optional<char> colorCodeForName(const std::string &name);

std::string white();
std::string gray();
std::string green();
std::string red();
std::string reset();

std::string prefixed(const std::string &text);

std::string success(const std::string &text);
std::string failure(const std::string &text);
std::string info(const std::string &text);
std::string highlight(const std::string &value);
std::string decimal(double value, int precision = 1);

std::string moduleEnabled(const std::string &name, const std::string &language = "en");
std::string moduleDisabled(const std::string &name, const std::string &language = "en");
std::string settingChanged(const std::string &label, const std::string &value, const std::string &language = "en");
std::string settingsUpdated(const std::string &name, const std::string &language = "en");

}
