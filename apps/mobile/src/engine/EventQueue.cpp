#include "solar/mobile/engine/EventQueue.h"

#include "solar/core/JsonWriter.h"

#include <utility>

namespace solar::mobile {
namespace {

constexpr size_t kCapacity = 64;

}

void EventQueue::push(std::string event) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.size() >= kCapacity) {
        return;
    }
    events_.push_back(std::move(event));
}

void EventQueue::publishString(const std::string &kind, const std::string &value) {
    push(json_writer::Object().string("Kind", kind).string("Value", value).str());
}

void EventQueue::publishBoolean(const std::string &kind, bool value) {
    push(json_writer::Object().string("Kind", kind).boolean("Value", value).str());
}

std::string EventQueue::next() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.empty()) {
        return {};
    }
    auto event = std::move(events_.front());
    events_.pop_front();
    return event;
}

void EventQueue::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();
}

}
