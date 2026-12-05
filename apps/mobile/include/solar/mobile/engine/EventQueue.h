#pragma once

#include <deque>
#include <mutex>
#include <string>

namespace solar::mobile {

class EventQueue {
public:
    void publishString(const std::string &kind, const std::string &value);
    void publishBoolean(const std::string &kind, bool value);
    std::string next();
    void clear();

private:
    void push(std::string event);

    std::mutex mutex_;
    std::deque<std::string> events_;
};

}
