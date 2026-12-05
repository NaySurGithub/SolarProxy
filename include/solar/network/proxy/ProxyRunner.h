#pragma once

#include "solar/network/proxy/Proxy.h"

#include <atomic>
#include <exception>
#include <thread>

namespace solar {

class ProxyRunner {
public:
    explicit ProxyRunner(ProxyOptions options);
    ~ProxyRunner();

    ProxyRunner(const ProxyRunner &) = delete;
    ProxyRunner &operator=(const ProxyRunner &) = delete;

    void stop();
    bool finished() const;
    void rethrowFailure() const;
    Proxy &proxy();

private:
    Proxy proxy_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> finished_{false};
    std::exception_ptr failure_;
    std::thread thread_;
};

}
