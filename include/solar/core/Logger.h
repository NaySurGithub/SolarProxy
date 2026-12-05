#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace solar {

enum class LogLevel {
    Debug,
    Info,
    Warning,
    Error
};

std::string_view toString(LogLevel level);

class Logger {
public:
    using Sink = std::function<void(LogLevel level, std::string_view category, const std::string &message)>;

    Logger() = default;
    Logger(Sink sink, LogLevel minimumLevel);

    static Sink consoleSink();

    void debug(std::string_view category, const std::string &message) const;
    void info(std::string_view category, const std::string &message) const;
    void warning(std::string_view category, const std::string &message) const;
    void error(std::string_view category, const std::string &message) const;

    bool enabled(LogLevel level) const;

private:
    void write(LogLevel level, std::string_view category, const std::string &message) const;

    Sink sink_;
    LogLevel minimumLevel_ = LogLevel::Info;
};

}
