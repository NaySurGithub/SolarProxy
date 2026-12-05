#include "solar/network/net/NetherNetEndpoint.h"
#include "solar/network/net/Target.h"

#include "Network/Http/HttpClient.h"

#include <stdexcept>
#include <vector>

namespace {

std::vector<std::string> requests;
std::string statusUrl;
std::string statusJson = R"({"name":"Local fixture","protocol":2225})";

void check(bool condition, const char *description) {
    if (!condition) {
        throw std::runtime_error(description);
    }
}

}

bool HttpClient::request(const std::string &method, const std::string &url, const Headers &, const std::string &,
                         HttpResponse &response, std::string &, int, size_t, const std::atomic<bool> *,
                         const std::function<void(size_t)> &, const std::string &) {
    check(method == "GET", "endpoint probe sent a non-GET request");
    requests.push_back(url);
    if (url != statusUrl) {
        return false;
    }
    response.mStatus = 200;
    response.mBody = statusJson;
    return true;
}

int main() {
    statusUrl = "https://[::1]:19133/v1/join";
    auto secure = solar::findNetherNetEndpoint("::1", 19133);
    check(secure && *secure == "https://[::1]:19133", "HTTPS signaling address was lost");
    check(requests == std::vector<std::string>{statusUrl}, "HTTPS status should finish probing");
    requests.clear();
    check(solar::findNetherNetEndpoint("::1", 19133) == secure && requests.empty(),
          "a repeated connection should reuse the detected HTTPS address");

    statusUrl = "http://example.test:19000/v1/join";
    const auto plain = solar::probeNetherNetEndpoint("example.test", 19000, 500);
    check(plain && plain->url == "http://example.test:19000" && plain->status.protocol == 2225,
          "plain HTTP fallback failed");
    check(requests == std::vector<std::string>{"https://example.test:19000/v1/join", statusUrl},
          "explicit non-default ports must probe only that port");

    requests.clear();
    statusUrl = "http://default.test:80/v1/join";
    const auto website = solar::probeNetherNetEndpoint("default.test", 19132, 500);
    check(website && website->url == "http://default.test:80", "default port did not find HTTP signaling on port 80");
    check(requests == std::vector<std::string>{"https://default.test:19132/v1/join",
          "https://default.test:443/v1/join", "http://default.test:19132/v1/join", statusUrl},
          "default-port signaling URLs were not tried in Bedrock order");

    const auto https = solar::Target::parse("https://default.test", solar::Transport::NetherNet);
    const auto http = solar::Target::parse("http://[::1]", solar::Transport::NetherNet);
    check(https.port == 443 && https.endpoint == "https://default.test:443",
          "explicit HTTPS URL without a port did not use 443");
    check(http.port == 80 && http.endpoint == "http://[::1]:80",
          "explicit HTTP URL without a port did not use 80");

    statusUrl = "https://invalid.test:19132/v1/join";
    statusJson = R"({"name":true,"protocol":"2225"})";
    check(!solar::probeNetherNetEndpoint("invalid.test", 19132, 500),
          "unrelated JSON was accepted as a NetherNet status");

    requests.clear();
    const std::atomic<bool> cancelled{true};
    check(!solar::findNetherNetEndpoint("::1", 19133, &cancelled) && requests.empty(),
          "cancelled probe returned a signaling endpoint");
}
