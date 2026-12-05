#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace solar::mobile {

inline constexpr const char *kOAuthTokenCredential = "oauth_token";
inline constexpr const char *kAccountsCredential = "accounts";

class CredentialStore {
public:
    virtual ~CredentialStore() = default;

    virtual std::optional<std::string> load(const std::string &key) = 0;
    virtual void store(const std::string &key, const std::string &data) = 0;
    virtual void remove(const std::string &key) = 0;
};

class FileCredentialStore final : public CredentialStore {
public:
    explicit FileCredentialStore(std::filesystem::path directory);

    std::optional<std::string> load(const std::string &key) override;
    void store(const std::string &key, const std::string &data) override;
    void remove(const std::string &key) override;

    std::filesystem::path pathFor(const std::string &key) const;

private:
    std::filesystem::path directory_;
};

void writeFileAtomically(const std::filesystem::path &path, const std::string &data);

}
