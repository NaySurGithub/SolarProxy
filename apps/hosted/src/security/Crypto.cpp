#include "solar/hosted/security/Crypto.h"

#include "Network/Crypto/Base64.h"

#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>

#include <memory>
#include <stdexcept>
#include <vector>

namespace solar::hosted::crypto {
namespace {

constexpr size_t kKeySize = 32;
constexpr size_t kNonceSize = 12;
constexpr size_t kTagSize = 16;
const std::string kTokenFormat = "v1";
const std::string kKeySalt = "solar-minecraft-accounts";
const std::string kKeyInfo = "refresh-token-encryption";

using CipherContext = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
using KeyContext = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;

std::vector<std::string> split(const std::string &value, char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const auto end = value.find(separator, start);
        parts.push_back(value.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) {
            return parts;
        }
        start = end + 1;
    }
}

std::string decodeUrl(const std::string &text) {
    std::string decoded;
    if (!Base64::decodeUrl(text, decoded)) {
        throw std::runtime_error("Invalid base64 in encrypted Microsoft token");
    }
    return decoded;
}

const unsigned char *bytes(const std::string &value) {
    return reinterpret_cast<const unsigned char *>(value.data());
}

}

std::string hkdfSha256(const std::string &secret, const std::string &salt, const std::string &info, size_t length) {
    KeyContext context(EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr), EVP_PKEY_CTX_free);
    std::string output(length, '\0');
    size_t outputLength = length;
    if (!context || EVP_PKEY_derive_init(context.get()) <= 0 ||
        EVP_PKEY_CTX_set_hkdf_md(context.get(), EVP_sha256()) <= 0 ||
        EVP_PKEY_CTX_set1_hkdf_salt(context.get(), bytes(salt), static_cast<int>(salt.size())) <= 0 ||
        EVP_PKEY_CTX_set1_hkdf_key(context.get(), bytes(secret), static_cast<int>(secret.size())) <= 0 ||
        EVP_PKEY_CTX_add1_hkdf_info(context.get(), bytes(info), static_cast<int>(info.size())) <= 0 ||
        EVP_PKEY_derive(context.get(), reinterpret_cast<unsigned char *>(output.data()), &outputLength) <= 0 ||
        outputLength != length) {
        throw std::runtime_error("Could not derive the token encryption key");
    }
    return output;
}

std::string randomBytes(size_t count) {
    std::string output(count, '\0');
    if (RAND_bytes(reinterpret_cast<unsigned char *>(output.data()), static_cast<int>(count)) != 1) {
        throw std::runtime_error("Could not generate random bytes");
    }
    return output;
}

TokenCipher::TokenCipher(const std::string &sessionSecret)
    : key_(hkdfSha256(sessionSecret, kKeySalt, kKeyInfo, kKeySize)) {
}

std::string TokenCipher::decrypt(const std::string &encoded) const {
    const auto parts = split(encoded, '.');
    if (parts.size() != 4 || parts[0] != kTokenFormat) {
        throw std::runtime_error("Unsupported encrypted Microsoft token");
    }
    const auto nonce = decodeUrl(parts[1]);
    auto tag = decodeUrl(parts[2]);
    const auto ciphertext = decodeUrl(parts[3]);
    if (nonce.size() != kNonceSize || tag.size() != kTagSize) {
        throw std::runtime_error("Invalid encrypted Microsoft token layout");
    }
    CipherContext context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::string plaintext(ciphertext.size(), '\0');
    int length = 0;
    int finalLength = 0;
    const bool ok =
        context && EVP_DecryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(nonce.size()), nullptr) == 1 &&
        EVP_DecryptInit_ex(context.get(), nullptr, nullptr, bytes(key_), bytes(nonce)) == 1 &&
        EVP_DecryptUpdate(context.get(), reinterpret_cast<unsigned char *>(plaintext.data()), &length,
                          bytes(ciphertext), static_cast<int>(ciphertext.size())) == 1 &&
        EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_TAG, static_cast<int>(tag.size()), tag.data()) == 1 &&
        EVP_DecryptFinal_ex(context.get(), reinterpret_cast<unsigned char *>(plaintext.data()) + length,
                            &finalLength) == 1;
    if (!ok) {
        throw std::runtime_error("Could not decrypt Microsoft token; verify SESSION_SECRET");
    }
    plaintext.resize(static_cast<size_t>(length + finalLength));
    return plaintext;
}

std::string TokenCipher::encrypt(const std::string &plaintext) const {
    const auto nonce = randomBytes(kNonceSize);
    CipherContext context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::string ciphertext(plaintext.size(), '\0');
    std::string tag(kTagSize, '\0');
    int length = 0;
    int finalLength = 0;
    const bool ok =
        context && EVP_EncryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(nonce.size()), nullptr) == 1 &&
        EVP_EncryptInit_ex(context.get(), nullptr, nullptr, bytes(key_), bytes(nonce)) == 1 &&
        EVP_EncryptUpdate(context.get(), reinterpret_cast<unsigned char *>(ciphertext.data()), &length,
                          bytes(plaintext), static_cast<int>(plaintext.size())) == 1 &&
        EVP_EncryptFinal_ex(context.get(), reinterpret_cast<unsigned char *>(ciphertext.data()) + length,
                            &finalLength) == 1 &&
        EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_GET_TAG, static_cast<int>(tag.size()), tag.data()) == 1;
    if (!ok) {
        throw std::runtime_error("Could not encrypt Microsoft token");
    }
    ciphertext.resize(static_cast<size_t>(length + finalLength));
    return kTokenFormat + "." + Base64::encodeUrl(nonce) + "." + Base64::encodeUrl(tag) + "." +
           Base64::encodeUrl(ciphertext);
}

}
