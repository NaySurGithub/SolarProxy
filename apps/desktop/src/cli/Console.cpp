#include "solar/desktop/cli/Console.h"

#include <charconv>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace solar::desktop::console {
namespace {

constexpr std::string_view kIndent = "   ";
constexpr int kInvalidChoice = -1;

std::string trim(const std::string &value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

}

void initialize() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (output != INVALID_HANDLE_VALUE && GetConsoleMode(output, &mode)) {
        SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
#endif
}

void printBanner() {
    static constexpr std::string_view kLines[] = {
        "",
        "   ██████  ██████  ██       █████  ██████  ",
        "   ██      ██   ██ ██      ██   ██ ██   ██ ",
        "   ███████ ██   ██ ██      ███████ ██████  ",
        "        ██ ██   ██ ██      ██   ██ ██   ██ ",
        "   ██████  ██████  ███████ ██   ██ ██   ██ ",
        "",
        "   SolarProxy  ·  solar-proxy.com",
        "",
    };
    std::cout << kAccent;
    for (const auto line : kLines) {
        std::cout << line << '\n';
    }
    std::cout << kReset << std::flush;
}

void printHeading(const std::string &title) {
    std::cout << kAccent << kIndent << title << kReset << "\n\n";
}

void printOption(const std::string &key, const std::string &label) {
    std::cout << kIndent << kAccent << key << kReset << "  " << label << '\n';
}

void printLine(const std::string &text) {
    if (text.empty()) {
        std::cout << '\n';
        return;
    }
    std::cout << kIndent << text << '\n';
}

std::optional<std::string> readLine(const std::string &prompt) {
    std::cout << kIndent << prompt << "> " << std::flush;
    std::string line;
    if (!std::getline(std::cin, line)) {
        return std::nullopt;
    }
    return trim(line);
}

std::optional<int> readChoice(const std::string &prompt, int optionCount) {
    const auto line = readLine(prompt);
    if (!line) {
        return std::nullopt;
    }
    int value = 0;
    const auto *end = line->data() + line->size();
    const auto result = std::from_chars(line->data(), end, value);
    if (line->empty() || result.ec != std::errc{} || result.ptr != end || value < 0 || value > optionCount) {
        return kInvalidChoice;
    }
    return value;
}

}
