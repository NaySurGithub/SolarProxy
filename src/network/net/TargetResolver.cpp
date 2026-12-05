#include "solar/network/net/TargetResolver.h"

#include "solar/network/session/Session.h"

#include "Network/Session/RealmsService.h"

#include <algorithm>
#include <cctype>
#include <vector>

namespace solar {
namespace {

constexpr unsigned int kRealmTimeoutMs = 45000;
constexpr unsigned int kFriendTimeoutMs = 30000;
const std::string kNilUuid = "00000000-0000-0000-0000-000000000000";

std::string connectionAddress(const SessionConnectionTarget &target) {
    if (target.mTransportLayer == TransportLayer::NetherNet) {
        return target.mNetworkId;
    }
    return target.mHost + ":" + std::to_string(target.mPort);
}

void rejectVersionMismatch(const MultiplayerWorld &world, const ClientVersion &client) {
    if (world.mProtocol == 0 || client.protocol == 0 || world.mProtocol == client.protocol) {
        return;
    }
    const auto hostVersion = trimmedText(world.mVersion);
    const auto clientVersion = trimmedText(client.gameVersion);
    const auto host = hostVersion.empty() ? "protocol " + std::to_string(world.mProtocol) : hostVersion;
    const auto mine = clientVersion.empty() ? "protocol " + std::to_string(client.protocol) : clientVersion;
    throw TargetRejected("This friend is playing Minecraft " + host + " and you are on " + mine +
                         ". You both need the same version to play together.");
}

ResolvedTarget joinFriend(std::unique_ptr<MultiplayerSessionDirectory> directory, const std::string &handleId,
                          const ClientVersion &client, const std::atomic<bool> *cancel) {
    ResolvedTarget resolved;
    std::string error;
    if (!directory->join(handleId, kFriendTimeoutMs, cancel, resolved.connection, error)) {
        throw TargetRejected("This friend world is no longer open, or you are not allowed to join it.");
    }
    try {
        rejectVersionMismatch(directory->getWorld(), client);
    } catch (...) {
        directory->leave(error);
        throw;
    }
    resolved.address = connectionAddress(resolved.connection);
    if (resolved.address.empty() || resolved.address == ":0") {
        directory->leave(error);
        throw TargetRejected("This friend world published no connection details.");
    }
    resolved.friendSession = std::move(directory);
    return resolved;
}

ResolvedTarget realmTarget(RealmsService &realms, long long realmId, const std::atomic<bool> *cancel) {
    RealmAddress address;
    std::string error;
    if (!realms.requestAddress(realmId, kRealmTimeoutMs, cancel, address, error)) {
        throw TargetRejected("Solar could not resolve this Realm: " + error);
    }
    ResolvedTarget resolved;
    if (!address.toTarget(resolved.connection, error)) {
        throw TargetRejected("This Realm uses an unsupported connection: " + error);
    }
    resolved.address = connectionAddress(resolved.connection);
    return resolved;
}

}

std::string trimmedText(const std::string &value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

bool startsWithIgnoreCase(const std::string &value, const std::string &prefix) {
    return value.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), value.begin(), [](unsigned char left, unsigned char right) {
               return std::tolower(left) == std::tolower(right);
           });
}

std::string friendIdentifier(const std::string &value) {
    auto identifier = trimmedText(value);
    const auto cut = identifier.find_first_of(":?");
    if (cut != std::string::npos) {
        identifier = identifier.substr(0, cut);
    }
    return trimmedText(identifier);
}

void ResolvedTarget::applyTo(SessionOptions &options) const {
    if (server) {
        options.target = *server;
        options.configureConnection = {};
        options.outboundSignaling.reset();
        return;
    }
    if (connection.mTransportLayer == TransportLayer::RakNet) {
        options.target.transport = Transport::RakNet;
        options.target.host = connection.mHost;
        options.target.port = connection.mPort;
    }
    options.configureConnection = [route = connection](ClientConnectionSettings &settings) {
        route.applyTo(settings);
    };
}

ResolvedTarget resolveServerTarget(const std::string &address) {
    const auto value = trimmedText(address);
    const auto transport = value.find("://") == std::string::npos ? Transport::RakNet : Transport::NetherNet;
    Target parsed;
    try {
        parsed = Target::parse(value, transport);
    } catch (const std::invalid_argument &) {
        throw TargetRejected("The selected server address is invalid.");
    }

    ResolvedTarget resolved;
    if (transport == Transport::NetherNet) {
        resolved.address = parsed.endpoint;
    } else {
        const auto host = parsed.host.find(':') == std::string::npos ? parsed.host : "[" + parsed.host + "]";
        resolved.address = host + ":" + std::to_string(parsed.port);
    }
    resolved.server = std::move(parsed);
    return resolved;
}

ResolvedTarget resolveRealmById(long long realmId, MinecraftAuthentication &authentication,
                                const std::atomic<bool> *cancel) {
    if (realmId <= 0) {
        throw TargetRejected("The selected Realm ID is invalid.");
    }
    RealmsService realms(authentication);
    realms.setCancelFlag(cancel);
    return realmTarget(realms, realmId, cancel);
}

ResolvedTarget resolveRealmByCode(const std::string &code, MinecraftAuthentication &authentication,
                                  const std::atomic<bool> *cancel) {
    RealmsService realms(authentication);
    realms.setCancelFlag(cancel);
    RealmDescription realm;
    std::string error;
    if (!realms.requestRealmByCode(code, realm, error) && !realms.acceptInviteCode(code, realm, error)) {
        throw TargetRejected("Solar could not find this Realm: " + error);
    }
    return realmTarget(realms, realm.mId, cancel);
}

ResolvedTarget resolveFriendByXuid(const std::string &xuid, MinecraftAuthentication &authentication,
                                   const ClientVersion &client, const std::atomic<bool> *cancel) {
    if (xuid.empty()) {
        throw TargetRejected("The selected friend world is invalid.");
    }
    auto directory = std::make_unique<MultiplayerSessionDirectory>(authentication);
    std::vector<MultiplayerWorld> worlds;
    std::string error;
    if (!directory->queryWorlds(worlds, error)) {
        throw TargetRejected("Solar could not list your friends' worlds: " + error);
    }
    const auto world = std::find_if(worlds.begin(), worlds.end(), [&xuid](const MultiplayerWorld &candidate) {
        return trimmedText(candidate.mOwnerXuid) == xuid || trimmedText(candidate.mOwnerId) == xuid;
    });
    if (world == worlds.end()) {
        throw TargetRejected("This friend is not hosting a world you can join right now.");
    }
    rejectVersionMismatch(*world, client);
    return joinFriend(std::move(directory), world->mHandleId, client, cancel);
}

ResolvedTarget resolveFriendByHandle(const std::string &handle, MinecraftAuthentication &authentication,
                                     const ClientVersion &client, const std::atomic<bool> *cancel) {
    if (handle.size() != kNilUuid.size() || handle == kNilUuid) {
        throw TargetRejected("The selected friend world is invalid.");
    }
    return joinFriend(std::make_unique<MultiplayerSessionDirectory>(authentication), handle, client, cancel);
}

}
