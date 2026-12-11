#include "solar/network/net/EndpointSignaling.h"

#include "solar/network/net/Target.h"

#include "Network/Http/HttpClient.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#endif

namespace solar {
namespace {

constexpr size_t kMaximumSdpSize = 1024 * 1024;
constexpr std::string_view kJoinPath = "/v1/join/";
constexpr std::string_view kSdpPrefix = "v=0";
constexpr int kFirstSuccessfulStatus = 200;
constexpr int kFirstRedirectionStatus = 300;
const std::string kUserAgent = std::string("SolarProxy/") + SOLAR_VERSION;
constexpr size_t kMaximumInferredCandidates = 8;
constexpr std::string_view kInferredPriority = "1677721855";

bool globalAddress(const std::string &address) {
    std::array<unsigned char, 16> bytes{};
    if (inet_pton(AF_INET, address.c_str(), bytes.data()) == 1) {
        const int first = bytes[0];
        const int second = bytes[1];
        return !(first == 0 || first == 10 || first == 127 || first >= 224 ||
                 (first == 100 && second >= 64 && second <= 127) || (first == 169 && second == 254) ||
                 (first == 172 && second >= 16 && second <= 31) || (first == 192 && second == 168));
    }
    if (inet_pton(AF_INET6, address.c_str(), bytes.data()) == 1) {
        return (bytes[0] & 0xE0) == 0x20;
    }
    return false;
}

std::string resolveAddress(const std::string &host) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) {
        return {};
    }
    char text[INET_ADDRSTRLEN] = {};
    const auto *address = reinterpret_cast<const sockaddr_in *>(result->ai_addr);
    const bool converted = inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text)) != nullptr;
    freeaddrinfo(result);
    return converted ? text : std::string();
}

std::string inferCandidates(const std::string &answer, const std::string &publicAddress) {
    if (publicAddress.empty() || !globalAddress(publicAddress)) {
        return answer;
    }
    std::vector<std::string> ports;
    std::istringstream lines(answer);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("a=candidate:", 0) != 0) {
            continue;
        }
        std::istringstream fields(line.substr(12));
        std::string foundation, component, protocol, priority, address, port, typ, type;
        fields >> foundation >> component >> protocol >> priority >> address >> port >> typ >> type;
        if (type != "host" || globalAddress(address)) {
            return answer;
        }
        std::transform(protocol.begin(), protocol.end(), protocol.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (protocol == "udp" && std::find(ports.begin(), ports.end(), port) == ports.end() &&
            ports.size() < kMaximumInferredCandidates) {
            ports.push_back(port);
        }
    }
    if (ports.empty()) {
        return answer;
    }
    std::string added;
    unsigned int foundation = 90000000;
    for (const auto &port : ports) {
        added += "a=candidate:" + std::to_string(foundation++) + " 1 UDP " + std::string(kInferredPriority) + " " +
                 publicAddress + " " + port + " typ srflx raddr 0.0.0.0 rport 0\r\n";
    }
    const auto end = answer.find("a=end-of-candidates");
    if (end != std::string::npos) {
        return answer.substr(0, end) + added + answer.substr(end);
    }
    return answer + (answer.size() >= 2 && answer.compare(answer.size() - 2, 2, "\r\n") == 0 ? "" : "\r\n") + added;
}

}

EndpointSignaling::EndpointSignaling(std::string endpoint, const std::atomic<bool> *cancel)
    : endpoint_(Target::parse(endpoint, Transport::NetherNet).endpoint),
      host_(Target::parse(endpoint, Transport::NetherNet).host),
      networkId_(std::to_string(generateNetworkID())),
      cancel_(cancel) {
}

bool EndpointSignaling::cancelled() const {
    return stopped_.load() || (cancel_ != nullptr && cancel_->load());
}

const std::atomic<bool> *EndpointSignaling::cancelFlag() {
    return cancel_ != nullptr ? cancel_ : &stopped_;
}

bool EndpointSignaling::signal(const nethernet::Signal &signal, unsigned int timeoutMs, std::string &error) {
    error.clear();
    if (cancelled()) {
        error = "Endpoint signaling cancelled";
        return false;
    }
    if (signal.mType == nethernet::SIGNAL_TYPE_ERROR) {
        return true;
    }
    if (signal.mType != nethernet::SIGNAL_TYPE_OFFER) {
        error = "HTTP endpoint signaling only supports complete SDP offers";
        return false;
    }
    if (signal.mNetworkID != endpoint_) {
        error = "Unexpected endpoint signaling destination";
        return false;
    }
    if (signal.mData.empty() || signal.mData.size() > kMaximumSdpSize || timeoutMs == 0) {
        error = "Invalid SDP offer size or expired signaling deadline";
        return false;
    }

    const HttpClient::Headers headers{{"Content-Type", "application/sdp"}, {"User-Agent", kUserAgent}};
    const auto timeout = static_cast<int>(std::min<unsigned int>(timeoutMs, std::numeric_limits<int>::max()));
    const auto url = endpoint_ + std::string(kJoinPath) + networkId_;
    HttpResponse response;
    if (!HttpClient::request("POST", url, headers, signal.mData, response, error, timeout, kMaximumSdpSize,
                             cancelFlag())) {
        return false;
    }
    if (cancelled()) {
        error = "Endpoint signaling cancelled";
        return false;
    }
    if (response.mStatus < kFirstSuccessfulStatus || response.mStatus >= kFirstRedirectionStatus) {
        error = "NetherNet endpoint returned HTTP " + std::to_string(response.mStatus);
        return false;
    }
    if (response.mBody.empty() || response.mBody.size() > kMaximumSdpSize ||
        response.mBody.rfind(kSdpPrefix, 0) != 0) {
        error = "NetherNet endpoint returned an invalid SDP answer";
        return false;
    }

    nethernet::Signal answer;
    answer.mType = nethernet::SIGNAL_TYPE_ANSWER;
    answer.mConnectionID = signal.mConnectionID;
    answer.mNetworkID = signal.mNetworkID;
    answer.mData = inferCandidates(response.mBody, resolveAddress(host_));
    _dispatch(answer);
    return true;
}

bool EndpointSignaling::requestCredentials(nethernet::Credentials &credentials, unsigned int timeoutMs,
                                           std::string &error) {
    credentials = {};
    error.clear();
    if (cancelled() || timeoutMs == 0) {
        error = "Endpoint signaling cancelled or deadline expired";
        return false;
    }
    // HTTP signaling hands out no ICE servers. Without a server reflexive candidate the offer carries only
    // private addresses, and a server behind Docker or a NAT (BDS 1.26.70 answers with its container address)
    // has no way to reach the proxy. Public STUN servers give the offer the proxy's public address, as the game
    // offers its own.
    nethernet::IceServer stun;
    stun.mUrls = {"stun:stun.l.google.com:19302", "stun:stun.cloudflare.com:3478"};
    credentials.mIceServers.push_back(std::move(stun));
    return true;
}

std::string EndpointSignaling::getNetworkID() const {
    return networkId_;
}

bool EndpointSignaling::isTrickleIceDisabled() const {
    return true;
}

void EndpointSignaling::close() {
    if (!stopped_.exchange(true)) {
        _markClosed("Endpoint signaling closed");
    }
}

}
