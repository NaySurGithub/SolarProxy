#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace solar::desktop::console {

inline constexpr std::string_view kAccent = "\033[38;5;220m";
inline constexpr std::string_view kSuccess = "\033[32m";
inline constexpr std::string_view kWarning = "\033[33m";
inline constexpr std::string_view kMuted = "\033[90m";
inline constexpr std::string_view kReset = "\033[0m";

void initialize();
void printBanner();
void printHeading(const std::string &title);
void printOption(const std::string &key, const std::string &label);
void printLine(const std::string &text = {});

std::optional<std::string> readLine(const std::string &prompt);
std::optional<int> readChoice(const std::string &prompt, int optionCount);

}
