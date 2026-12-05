#include "solar/core/Identifiers.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>

#include <openssl/sha.h>

namespace solar {

namespace {

std::string formatUuid(const unsigned char *bytes) {
    char text[37];
    std::snprintf(text, sizeof(text), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", bytes[0],
                  bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7], bytes[8], bytes[9], bytes[10],
                  bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
    return text;
}

std::string uuidBytes(const std::string &uuid) {
    std::string bytes;
    for (size_t index = 0; index + 1 < uuid.size();) {
        if (uuid[index] == '-') {
            ++index;
            continue;
        }
        bytes += static_cast<char>(std::stoi(uuid.substr(index, 2), nullptr, 16));
        index += 2;
    }
    return bytes;
}

}

std::string randomUuid() {
    std::random_device device;
    std::uniform_int_distribution<int> distribution(0, 255);
    unsigned char bytes[16];
    for (auto &byte : bytes) {
        byte = static_cast<unsigned char>(distribution(device));
    }
    bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3f) | 0x80);
    return formatUuid(bytes);
}

std::string nameUuid(const std::string &space, const std::string &name) {
    const auto input = uuidBytes(space) + name;
    unsigned char digest[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char *>(input.data()), input.size(), digest);
    digest[6] = static_cast<unsigned char>((digest[6] & 0x0f) | 0x50);
    digest[8] = static_cast<unsigned char>((digest[8] & 0x3f) | 0x80);
    return formatUuid(digest);
}

bool isUuid(const std::string &value) {
    if (value.size() != 36) {
        return false;
    }
    for (size_t index = 0; index < value.size(); ++index) {
        const bool dash = index == 8 || index == 13 || index == 18 || index == 23;
        if (dash ? value[index] != '-' : !std::isxdigit(static_cast<unsigned char>(value[index]))) {
            return false;
        }
    }
    return true;
}

std::string utcTimestamp() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

}
