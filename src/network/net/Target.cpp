#include "solar/network/net/Target.h"

#include <charconv>
#include <stdexcept>
#include <string_view>

namespace solar {
namespace {

constexpr std::string_view kSchemeSeparator = "://";
constexpr std::string_view kForbiddenAuthorityCharacters = "/?#@\\ \t\r\n";
constexpr unsigned int kMaximumPort = 65535;

struct Authority {
    std::string host;
    std::string encodedHost;
    std::string port;
};

Authority splitBracketedAuthority(const std::string &authority) {
    const auto end = authority.find(']');
    if (end == std::string::npos || end == 1) {
        throw std::invalid_argument("Invalid bracketed IPv6 target");
    }
    Authority result;
    result.host = authority.substr(1, end - 1);
    result.encodedHost = authority.substr(0, end + 1);
    if (end + 1 < authority.size()) {
        if (authority[end + 1] != ':') {
            throw std::invalid_argument("Unexpected text after IPv6 target");
        }
        result.port = authority.substr(end + 2);
        if (result.port.empty()) {
            throw std::invalid_argument("Missing target port");
        }
    }
    return result;
}

Authority splitPlainAuthority(const std::string &authority) {
    const auto colon = authority.find(':');
    if (colon != std::string::npos && authority.find(':', colon + 1) != std::string::npos) {
        throw std::invalid_argument("IPv6 targets require brackets");
    }
    Authority result;
    result.host = authority.substr(0, colon);
    result.encodedHost = result.host;
    if (colon != std::string::npos) {
        result.port = authority.substr(colon + 1);
        if (result.port.empty()) {
            throw std::invalid_argument("Missing target port");
        }
    }
    return result;
}

uint16_t parsePort(const std::string &text) {
    unsigned int port = 0;
    const auto *end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, port);
    if (result.ec != std::errc{} || result.ptr != end || port < 1 || port > kMaximumPort) {
        throw std::invalid_argument("Target port must be between 1 and 65535");
    }
    return static_cast<uint16_t>(port);
}

}

Target Target::parse(const std::string &address, Transport transport) {
    Target target;
    target.transport = transport;
    std::string authority = address;
    std::string scheme = "http";

    const auto schemeEnd = authority.find(kSchemeSeparator);
    if (schemeEnd != std::string::npos) {
        scheme = authority.substr(0, schemeEnd);
        if (transport != Transport::NetherNet || (scheme != "http" && scheme != "https")) {
            throw std::invalid_argument("Target scheme must be HTTP or HTTPS for NetherNet");
        }
        authority.erase(0, schemeEnd + kSchemeSeparator.size());
    }
    if (!authority.empty() && authority.back() == '/') {
        authority.pop_back();
    }
    if (authority.empty() || authority.find_first_of(kForbiddenAuthorityCharacters) != std::string::npos) {
        throw std::invalid_argument("Target must contain a host and optional port, without credentials or path");
    }

    const auto parts = authority.front() == '[' ? splitBracketedAuthority(authority) : splitPlainAuthority(authority);
    if (parts.host.empty() || parts.host.find_first_of("[]") != std::string::npos) {
        throw std::invalid_argument("Invalid target host");
    }
    target.host = parts.host;
    if (!parts.port.empty()) {
        target.port = parsePort(parts.port);
    } else if (schemeEnd != std::string::npos) {
        target.port = scheme == "https" ? 443 : 80;
    }
    if (transport == Transport::NetherNet) {
        target.endpoint = scheme + "://" + parts.encodedHost + ":" + std::to_string(target.port);
    }
    return target;
}

}
