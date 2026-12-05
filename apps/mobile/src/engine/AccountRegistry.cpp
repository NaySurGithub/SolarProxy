#include "solar/mobile/engine/AccountRegistry.h"

#include "solar/core/Identifiers.h"
#include "solar/core/JsonWriter.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>

namespace solar::mobile {
namespace {

const std::string kNilUuid = "00000000-0000-0000-0000-000000000000";

std::string field(const json::Value &object, const char *key) {
    const auto *value = object.get(key);
    return value == nullptr ? std::string() : value->string();
}

}

AccountRegistry::AccountRegistry(std::shared_ptr<CredentialStore> store) : store_(std::move(store)) {
}

void AccountRegistry::setStore(std::shared_ptr<CredentialStore> store) {
    std::lock_guard<std::mutex> lock(mutex_);
    store_ = std::move(store);
    loaded_ = false;
    accounts_.clear();
    currentId_.clear();
}

void AccountRegistry::loadLocked() {
    if (loaded_) {
        return;
    }
    loaded_ = true;
    std::optional<std::string> stored;
    try {
        stored = store_->load(kAccountsCredential);
    } catch (const std::exception &) {
        return;
    }
    if (!stored) {
        return;
    }
    const auto root = json::parse(*stored);
    if (root == nullptr || !root->isObject()) {
        return;
    }
    const auto current = field(*root, "current");
    currentId_ = isUuid(current) && current != kNilUuid ? current : std::string();
    const auto *accounts = root->get("accounts");
    if (accounts == nullptr || !accounts->isArray()) {
        return;
    }
    for (const auto &entry : accounts->mArray) {
        AccountRecord record;
        record.id = field(*entry, "id");
        if (!isUuid(record.id)) {
            continue;
        }
        record.name = field(*entry, "name");
        record.xuid = field(*entry, "xuid");
        record.createdAt = field(*entry, "createdAt");
        record.lastUsedAt = field(*entry, "lastUsedAt");
        record.avatarUrl = field(*entry, "avatarUrl");
        accounts_.push_back(std::move(record));
    }
}

void AccountRegistry::persistLocked() {
    std::string accounts = "[";
    for (size_t index = 0; index < accounts_.size(); ++index) {
        const auto &account = accounts_[index];
        if (index != 0) {
            accounts += ",";
        }
        accounts += json_writer::Object()
                        .string("id", account.id)
                        .string("name", account.name)
                        .string("xuid", account.xuid)
                        .boolean("current", false)
                        .string("createdAt", account.createdAt)
                        .string("lastUsedAt", account.lastUsedAt)
                        .string("avatarUrl", account.avatarUrl)
                        .str();
    }
    accounts += "]";
    const auto current = currentId_.empty() ? kNilUuid : currentId_;
    try {
        store_->store(kAccountsCredential, json_writer::Object().string("current", current).raw("accounts", accounts).str());
    } catch (const std::exception &) {
    }
}

std::string AccountRegistry::listJson() {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    std::string result = "[";
    for (size_t index = 0; index < accounts_.size(); ++index) {
        const auto &account = accounts_[index];
        json_writer::Object entry;
        entry.string("id", account.id);
        if (!account.name.empty()) {
            entry.string("name", account.name).string("gamertag", account.name);
        }
        if (!account.xuid.empty()) {
            entry.string("xuid", account.xuid);
        }
        entry.boolean("current", account.id == currentId_);
        if (!account.createdAt.empty()) {
            entry.string("createdAt", account.createdAt);
        }
        if (!account.lastUsedAt.empty()) {
            entry.string("lastUsedAt", account.lastUsedAt);
        }
        if (!account.avatarUrl.empty()) {
            entry.string("avatarUrl", account.avatarUrl);
        }
        if (index != 0) {
            result += ",";
        }
        result += entry.str();
    }
    return result + "]";
}

void AccountRegistry::select(const std::string &id) {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    const auto found = std::find_if(accounts_.begin(), accounts_.end(), [&id](const AccountRecord &account) {
        return account.id == id;
    });
    if (!isUuid(id) || found == accounts_.end()) {
        throw std::invalid_argument("switch account: unknown account \"" + id + "\"");
    }
    currentId_ = id;
    persistLocked();
}

bool AccountRegistry::remove(const std::string &id) {
    if (!isUuid(id)) {
        throw std::invalid_argument("delete account: invalid account id");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    const bool wasCurrent = currentId_ == id;
    accounts_.erase(std::remove_if(accounts_.begin(), accounts_.end(),
                                   [&id](const AccountRecord &account) {
                                       return account.id == id;
                                   }),
                    accounts_.end());
    if (wasCurrent) {
        currentId_.clear();
    }
    persistLocked();
    return wasCurrent;
}

void AccountRegistry::selectIdentity(const std::string &name, const std::string &xuid) {
    if (name.empty() || xuid.empty()) throw std::invalid_argument("Xbox profile is incomplete");
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    const auto now = utcTimestamp();
    auto found = std::find_if(accounts_.begin(), accounts_.end(), [&xuid](const AccountRecord &account) {
        return account.xuid == xuid;
    });
    if (found == accounts_.end()) {
        currentId_ = randomUuid();
        accounts_.push_back({currentId_, name, xuid, now, now, {}});
    } else {
        currentId_ = found->id;
        found->name = name;
        found->lastUsedAt = now;
    }
    persistLocked();
}

void AccountRegistry::ensureCurrent(const std::string &name, const std::string &xuid) {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    const auto now = utcTimestamp();
    if (currentId_.empty()) {
        currentId_ = randomUuid();
    }
    const auto found = std::find_if(accounts_.begin(), accounts_.end(), [this](const AccountRecord &account) {
        return account.id == currentId_;
    });
    if (found == accounts_.end()) {
        accounts_.push_back({currentId_, name, xuid, now, now, {}});
    } else {
        if (!name.empty()) {
            found->name = name;
        }
        if (!xuid.empty()) {
            found->xuid = xuid;
        }
        found->lastUsedAt = now;
    }
    persistLocked();
}

std::string AccountRegistry::currentId() {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    return currentId_;
}

std::string AccountRegistry::currentXuid() {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    for (const auto &account : accounts_) {
        if (account.id == currentId_) return account.xuid;
    }
    return {};
}

bool AccountRegistry::currentHasAvatar() {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    for (const auto &account : accounts_) {
        if (account.id == currentId_) return !account.avatarUrl.empty();
    }
    return false;
}

void AccountRegistry::setAvatar(const std::string &xuid, const std::string &url) {
    std::lock_guard<std::mutex> lock(mutex_);
    loadLocked();
    for (auto &account : accounts_) {
        if (account.xuid == xuid && account.avatarUrl != url) {
            account.avatarUrl = url;
            persistLocked();
        }
    }
}

}
