#pragma once

#include <cstddef>
#include <string>

namespace solar::hosted::crypto {

std::string hkdfSha256(const std::string &secret, const std::string &salt, const std::string &info, size_t length);
std::string randomBytes(size_t count);

class TokenCipher {
public:
    explicit TokenCipher(const std::string &sessionSecret);

    std::string decrypt(const std::string &encoded) const;
    std::string encrypt(const std::string &plaintext) const;

private:
    std::string key_;
};

}
