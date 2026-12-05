#include "solar/hosted/target/TargetResolver.h"

#include <cstdlib>

namespace solar::hosted {
namespace {

const std::string kRealmPrefix = "realm/";
const std::string kFriendXuidPrefix = "friend_xuid/";
const std::string kFriendHandlePrefix = "friend/";

long long parseRealmId(const std::string &value) {
    char *end = nullptr;
    const long long realmId = std::strtoll(value.c_str(), &end, 10);
    if (value.empty() || end == nullptr || *end != '\0' || realmId <= 0) {
        throw TargetRejected("The selected Realm ID is invalid. Refresh the Realms list on the Solar website.");
    }
    return realmId;
}

}

ResolvedTarget resolveTarget(const std::string &target, MinecraftAuthentication &authentication,
                             const ClientVersion &client, const std::atomic<bool> *cancel) {
    const auto value = trimmedText(target);
    if (value.empty()) {
        throw TargetRejected("The selected Solar connection has no destination.");
    }
    if (startsWithIgnoreCase(value, kRealmPrefix)) {
        return resolveRealmById(parseRealmId(trimmedText(value.substr(kRealmPrefix.size()))), authentication, cancel);
    }
    if (startsWithIgnoreCase(value, kFriendXuidPrefix)) {
        return resolveFriendByXuid(friendIdentifier(value.substr(kFriendXuidPrefix.size())), authentication, client,
                                   cancel);
    }
    if (startsWithIgnoreCase(value, kFriendHandlePrefix)) {
        return resolveFriendByHandle(friendIdentifier(value.substr(kFriendHandlePrefix.size())), authentication,
                                     client, cancel);
    }
    if (value.find(':') == std::string::npos) {
        throw TargetRejected("The selected server address is invalid. Create a new connection on the Solar website.");
    }
    return resolveServerTarget(value);
}

}
