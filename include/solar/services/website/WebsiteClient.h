#pragma once

#include "Network/Http/HttpClient.h"

#include <cstddef>
#include <string>

namespace solar {

inline constexpr const char *kDefaultWebsiteUrl = "https://solar-proxy.com";

class WebsiteClient {
public:
    WebsiteClient(std::string baseUrl, std::string secret);

    const std::string &baseUrl() const;

    HttpResponse get(const std::string &path, const HttpClient::Headers &headers, size_t maximumSize) const;
    HttpResponse postJson(const std::string &path, const std::string &body, const HttpClient::Headers &headers) const;
    HttpResponse deleteJson(const std::string &path, const std::string &body, const HttpClient::Headers &headers) const;
    HttpClient::Headers signature(const std::string &canonicalPrefix) const;

    static std::string escapePath(const std::string &segment);

private:
    std::string baseUrl_;
    std::string secret_;
};

}
