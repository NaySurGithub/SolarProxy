#include "solar/network/proxy/ProxyRunner.h"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

constexpr std::chrono::milliseconds kReadyPollInterval{20};

}

ProxyRunner::ProxyRunner(ProxyOptions options) : proxy_(std::move(options)) {
    thread_ = std::thread([this] {
        try {
            proxy_.run(stop_);
        } catch (...) {
            failure_ = std::current_exception();
        }
        finished_.store(true);
    });
    while (!proxy_.isReady() && !finished_.load()) {
        std::this_thread::sleep_for(kReadyPollInterval);
    }
    if (finished_.load()) {
        thread_.join();
        rethrowFailure();
        throw std::runtime_error("The proxy stopped before it was ready");
    }
}

ProxyRunner::~ProxyRunner() {
    stop();
}

void ProxyRunner::stop() {
    stop_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ProxyRunner::finished() const {
    return finished_.load();
}

void ProxyRunner::rethrowFailure() const {
    if (failure_) {
        std::rethrow_exception(failure_);
    }
}

Proxy &ProxyRunner::proxy() {
    return proxy_;
}

}
