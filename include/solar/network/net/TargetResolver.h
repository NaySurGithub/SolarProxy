#pragma once

#include "solar/network/net/Target.h"

#include "Network/Auth/MinecraftAuthentication.h"
#include "Network/Session/MultiplayerSessionDirectory.h"
#include "Network/Session/SessionConnectionTarget.h"

#include <atomic>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace solar {

struct SessionOptions;

class TargetRejected : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct ResolvedTarget {
    void applyTo(SessionOptions &options) const;

    std::optional<Target> server;
    SessionConnectionTarget connection;
    std::string address;
    std::unique_ptr<MultiplayerSessionDirectory> friendSession;
};

struct ClientVersion {
    int protocol = 0;
    std::string gameVersion;
};

ResolvedTarget resolveServerTarget(const std::string &address);
ResolvedTarget resolveRealmById(long long realmId, MinecraftAuthentication &authentication,
                                const std::atomic<bool> *cancel);
ResolvedTarget resolveRealmByCode(const std::string &code, MinecraftAuthentication &authentication,
                                  const std::atomic<bool> *cancel);
ResolvedTarget resolveFriendByXuid(const std::string &xuid, MinecraftAuthentication &authentication,
                                   const ClientVersion &client, const std::atomic<bool> *cancel);
ResolvedTarget resolveFriendByHandle(const std::string &handle, MinecraftAuthentication &authentication,
                                     const ClientVersion &client, const std::atomic<bool> *cancel);

std::string trimmedText(const std::string &value);
bool startsWithIgnoreCase(const std::string &value, const std::string &prefix);
std::string friendIdentifier(const std::string &value);

}
