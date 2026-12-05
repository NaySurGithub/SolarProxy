#include "solar/desktop/cli/LogConfig.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

namespace solar::desktop {
namespace {

constexpr const char *kLogVariable = "SOLAR_LOG";

std::string normalized(const char *value) {
    std::string result = value == nullptr ? "" : value;
    result.erase(std::remove_if(result.begin(), result.end(),
                                [](unsigned char character) {
                                    return std::isspace(character);
                                }),
                 result.end());
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return result;
}

Logger::Sink categorySink(std::string category) {
    return [category = std::move(category), console = Logger::consoleSink()](
               LogLevel level, std::string_view eventCategory, const std::string &message) {
        if (level >= LogLevel::Info || eventCategory.find(category) != std::string_view::npos) {
            console(level, eventCategory, message);
        }
    };
}

}

Logger loggerFromEnvironment() {
    const auto value = normalized(std::getenv(kLogVariable));
    if (value.empty() || value == "error") {
        return Logger(Logger::consoleSink(), LogLevel::Error);
    }
    if (value == "debug") {
        return Logger(Logger::consoleSink(), LogLevel::Debug);
    }
    if (value == "info") {
        return Logger(Logger::consoleSink(), LogLevel::Info);
    }
    if (value == "warn") {
        return Logger(Logger::consoleSink(), LogLevel::Warning);
    }
    return Logger(categorySink(value), LogLevel::Debug);
}

}
