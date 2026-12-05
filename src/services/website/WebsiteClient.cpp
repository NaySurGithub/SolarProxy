#include "solar/services/website/WebsiteClient.h"

#include "solar/core/Hash.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

constexpr int kRequestTimeoutMs = 30000;
constexpr size_t kMaximumJsonResponse = 1024 * 1024;

int64_t unixSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

}

WebsiteClient::WebsiteClient(std::string baseUrl, std::string secret)
    : baseUrl_(std::move(baseUrl)), secret_(std::move(secret)) {
    while (!baseUrl_.empty() && baseUrl_.back() == '/') {
        baseUrl_.pop_back();
    }
    if (baseUrl_.empty()) {
        baseUrl_ = kDefaultWebsiteUrl;
    }
}

const std::string &WebsiteClient::baseUrl() const {
    return baseUrl_;
}

HttpResponse WebsiteClient::get(const std::string &path, const HttpClient::Headers &headers,
                                size_t maximumSize) const {
    HttpResponse response;
    std::string error;
    if (!HttpClient::request("GET", baseUrl_ + path, headers, {}, response, error, kRequestTimeoutMs, maximumSize)) {
        throw std::runtime_error("Website request failed (" + path + "): " + error);
    }
    return response;
}

HttpResponse WebsiteClient::postJson(const std::string &path, const std::string &body,
                                     const HttpClient::Headers &headers) const {
    auto allHeaders = headers;
    allHeaders.emplace_back("Content-Type", "application/json");
    HttpResponse response;
    std::string error;
    if (!HttpClient::request("POST", baseUrl_ + path, allHeaders, body, response, error, kRequestTimeoutMs,
                             kMaximumJsonResponse)) {
        throw std::runtime_error("Website request failed (" + path + "): " + error);
    }
    return response;
}

HttpResponse WebsiteClient::deleteJson(const std::string &path, const std::string &body,
                                       const HttpClient::Headers &headers) const {
    auto allHeaders = headers;
    allHeaders.emplace_back("Content-Type", "application/json");
    HttpResponse response;
    std::string error;
    if (!HttpClient::request("DELETE", baseUrl_ + path, allHeaders, body, response, error, kRequestTimeoutMs,
                             kMaximumJsonResponse)) {
        throw std::runtime_error("Website request failed (" + path + "): " + error);
    }
    return response;
}

HttpClient::Headers WebsiteClient::signature(const std::string &canonicalPrefix) const {
    if (secret_.empty()) {
        return {};
    }
    const auto timestamp = std::to_string(unixSeconds());
    return {
        {"X-Solar-Timestamp", timestamp},
        {"X-Solar-Signature", hash::hmacSha256Hex(secret_, canonicalPrefix + ":" + timestamp)},
    };
}

std::string WebsiteClient::escapePath(const std::string &segment) {
    std::string result;
    for (const unsigned char character : segment) {
        if (std::isalnum(character) || character == '-' || character == '_' || character == '.' || character == '~') {
            result += static_cast<char>(character);
        } else {
            char escaped[4];
            std::snprintf(escaped, sizeof(escaped), "%%%02X", character);
            result += escaped;
        }
    }
    return result;
}

}
