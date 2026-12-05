#include "solar/hosted/logging/HostedLogger.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace solar::hosted {
namespace {

const std::string kLogFileName = "hosted.log";

std::string timestamp() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

struct LogFile {
    std::mutex mutex;
    std::ofstream stream;
};

}

Logger createHostedLogger(const std::filesystem::path &dataDirectory, bool enabled) {
    if (!enabled) {
        return Logger();
    }
    std::filesystem::create_directories(dataDirectory);
    auto file = std::make_shared<LogFile>();
    file->stream.open(dataDirectory / kLogFileName, std::ios::app);
    if (!file->stream) {
        throw std::runtime_error("Could not open " + (dataDirectory / kLogFileName).string());
    }
    auto sink = [file](LogLevel level, std::string_view category, const std::string &message) {
        const auto line = timestamp() + " [" + std::string(toString(level)) + "] [" + std::string(category) + "] " +
                          message + "\n";
        std::lock_guard<std::mutex> lock(file->mutex);
        std::cout << line;
        file->stream << line;
        file->stream.flush();
    };
    return Logger(sink, LogLevel::Debug);
}

}
