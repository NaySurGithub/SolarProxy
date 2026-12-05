#pragma once

#include "solar/mobile/engine/CredentialStore.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace solar::mobile {

struct AccountRecord {
    std::string id;
    std::string name;
    std::string xuid;
    std::string createdAt;
    std::string lastUsedAt;
    std::string avatarUrl;
};

class AccountRegistry {
public:
    explicit AccountRegistry(std::shared_ptr<CredentialStore> store);

    void setStore(std::shared_ptr<CredentialStore> store);
    std::string listJson();
    void select(const std::string &id);
    bool remove(const std::string &id);
    void selectIdentity(const std::string &name, const std::string &xuid);
    void ensureCurrent(const std::string &name, const std::string &xuid);
    std::string currentId();
    std::string currentXuid();
    bool currentHasAvatar();
    void setAvatar(const std::string &xuid, const std::string &url);

private:
    void loadLocked();
    void persistLocked();

    std::mutex mutex_;
    std::shared_ptr<CredentialStore> store_;
    std::vector<AccountRecord> accounts_;
    std::string currentId_;
    bool loaded_ = false;
};

}
