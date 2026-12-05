#include "solar/core/Logger.h"

#include <iostream>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <utility>

namespace solar {

std::string_view toString(LogLevel level) {
    switch (level) {
    case LogLevel::Debug:
        return "debug";
    case LogLevel::Info:
        return "info";
    case LogLevel::Warning:
        return "warn";
    case LogLevel::Error:
        return "error";
    }
    return "unknown";
}

Logger::Logger(Sink sink, LogLevel minimumLevel) : sink_(std::move(sink)), minimumLevel_(minimumLevel) {
}

Logger::Sink Logger::consoleSink() {
    return [](LogLevel level, std::string_view category, const std::string &message) {
        static std::mutex outputMutex;
        std::lock_guard<std::mutex> lock(outputMutex);
        auto &stream = level >= LogLevel::Warning ? std::cerr : std::cout;
        const auto now = std::chrono::system_clock::now();
        const auto seconds = std::chrono::system_clock::to_time_t(now);
        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &seconds);
#else
        localtime_r(&seconds, &local);
#endif
        stream << '[' << std::put_time(&local, "%H:%M:%S") << '.' << std::setfill('0') << std::setw(3)
               << milliseconds << std::setfill(' ') << "] [" << toString(level) << "] [" << category << "] "
               << message << std::endl;
    };
}

void Logger::debug(std::string_view category, const std::string &message) const {
    write(LogLevel::Debug, category, message);
}

void Logger::info(std::string_view category, const std::string &message) const {
    write(LogLevel::Info, category, message);
}

void Logger::warning(std::string_view category, const std::string &message) const {
    write(LogLevel::Warning, category, message);
}

void Logger::error(std::string_view category, const std::string &message) const {
    write(LogLevel::Error, category, message);
}

bool Logger::enabled(LogLevel level) const {
    return sink_ && level >= minimumLevel_;
}

void Logger::write(LogLevel level, std::string_view category, const std::string &message) const {
    if (enabled(level)) {
        sink_(level, category, message);
    }
}

}
