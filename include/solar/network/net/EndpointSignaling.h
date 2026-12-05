#pragma once

#include "Network/NetherNet/NetherNetSignaling.h"

#include <atomic>
#include <string>

namespace solar {

class EndpointSignaling final : public nethernet::Signaling {
public:
    explicit EndpointSignaling(std::string endpoint, const std::atomic<bool> *cancel = nullptr);

    bool signal(const nethernet::Signal &signal, unsigned int timeoutMs, std::string &error) override;
    bool requestCredentials(nethernet::Credentials &credentials, unsigned int timeoutMs, std::string &error) override;
    std::string getNetworkID() const override;
    bool isTrickleIceDisabled() const override;
    void close() override;

private:
    bool cancelled() const;
    const std::atomic<bool> *cancelFlag();

    const std::string endpoint_;
    const std::string host_;
    const std::string networkId_;
    const std::atomic<bool> *cancel_;
    std::atomic<bool> stopped_{false};
};

}
