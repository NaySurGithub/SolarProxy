#include "solar/network/net/NetherNetEndpoint.h"
#include "solar/network/net/Target.h"

#include "Core/Json/Json.h"
#include "Network/Http/HttpClient.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::string_view kStatusPath = "/v1/join";
constexpr int kHttpOk = 200;
constexpr size_t kMaximumStatusSize = 64 * 1024;
constexpr int kProbeTimeoutMs = 2000;
constexpr auto kRemembered = std::chrono::minutes(10);
const std::string kUserAgent = std::string("SolarProxy/") + SOLAR_VERSION;

std::string text(const json::Value &object, const char *key) {
    const auto *value = object.get(key);
    return value != nullptr && value->isString() ? value->mString : std::string();
}

int number(const json::Value &object, const char *key) {
    const auto *value = object.get(key);
    if (value == nullptr || !value->isNumber() || !std::isfinite(value->mNumber) ||
        value->mNumber < 0 || value->mNumber > std::numeric_limits<int>::max()) {
        return 0;
    }
    return static_cast<int>(std::lround(value->mNumber));
}

struct Probe {
    std::optional<std::string> url;
    Clock::time_point checked;
};

std::mutex probesMutex;
std::map<std::string, Probe> probes;

}

std::string endpointUrl(const std::string &host, uint16_t port, bool secure) {
    const bool ipv6 = host.find(':') != std::string::npos && host.front() != '[';
    return (secure ? "https://" : "http://") + (ipv6 ? "[" + host + "]" : host) + ":" + std::to_string(port);
}

std::optional<EndpointStatus> queryEndpoint(const std::string &endpoint, int timeoutMs,
                                            const std::atomic<bool> *cancel) {
    HttpResponse response;
    std::string error;
    const HttpClient::Headers headers{{"Accept", "application/json"}, {"User-Agent", kUserAgent}};
    if (!HttpClient::request("GET", endpoint + std::string(kStatusPath), headers, {}, response, error, timeoutMs,
                             kMaximumStatusSize, cancel) ||
        response.mStatus != kHttpOk) {
        return std::nullopt;
    }
    std::unique_ptr<json::Value> root;
    try {
        root = json::parse(response.mBody);
    } catch (const std::exception &) {
        return std::nullopt;
    }
    if (root == nullptr || !root->isObject()) {
        return std::nullopt;
    }
    const auto *name = root->get("name");
    const int protocol = number(*root, "protocol");
    if (name == nullptr || !name->isString() || protocol == 0) {
        return std::nullopt;
    }
    EndpointStatus status;
    status.name = name->mString;
    status.level = text(*root, "level");
    status.version = text(*root, "version");
    status.protocol = protocol;
    status.players = number(*root, "players");
    status.maxPlayers = number(*root, "maxPlayers");
    return status;
}

std::optional<EndpointProbe> probeNetherNetEndpoint(const std::string &host, uint16_t port, int timeoutMs,
                                                    const std::atomic<bool> *cancel) {
    if (timeoutMs <= 0 || (cancel && cancel->load())) {
        return std::nullopt;
    }
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    std::vector<std::string> urls;
    urls.push_back(endpointUrl(host, port, true));
    if (port == kDefaultBedrockPort) {
        urls.push_back(endpointUrl(host, 443, true));
    }
    urls.push_back(endpointUrl(host, port));
    if (port == kDefaultBedrockPort) {
        urls.push_back(endpointUrl(host, 80));
    }

    for (size_t index = 0; index < urls.size(); ++index) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (remaining <= 0 || (cancel && cancel->load())) {
            break;
        }
        const int timeout = std::max(static_cast<int>(remaining) / static_cast<int>(urls.size() - index), 1);
        if (auto status = queryEndpoint(urls[index], timeout, cancel)) {
            return EndpointProbe{std::move(urls[index]), std::move(*status)};
        }
    }
    return std::nullopt;
}

std::optional<std::string> findNetherNetEndpoint(const std::string &host, uint16_t port, const std::atomic<bool> *cancel) {
    if (cancel && cancel->load()) {
        return std::nullopt;
    }
    const auto key = endpointUrl(host, port);
    {
        std::lock_guard lock(probesMutex);
        const auto found = probes.find(key);
        if (found != probes.end() && Clock::now() - found->second.checked < kRemembered) {
            return found->second.url;
        }
    }
    const int timeout = port == kDefaultBedrockPort ? 2 * kProbeTimeoutMs : kProbeTimeoutMs;
    const auto probe = probeNetherNetEndpoint(host, port, timeout, cancel);
    auto url = probe ? std::optional<std::string>(probe->url) : std::nullopt;
    if (cancel == nullptr || !cancel->load()) {
        std::lock_guard lock(probesMutex);
        probes[key] = {url, Clock::now()};
    }
    return url;
}

}
