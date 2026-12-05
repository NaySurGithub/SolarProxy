#include "solar/desktop/servers/ServerMenu.h"
#include "solar/desktop/cli/Console.h"
#include "solar/network/net/Target.h"
#include "Network/Session/RealmsService.h"

#include <cstdio>
#include <iostream>
#include <utility>
#include <stdexcept>
#include <vector>

namespace solar::desktop {
namespace {

struct FeaturedServer {
    std::string name;
    std::string address;
};

const std::vector<FeaturedServer> kFeaturedServers = {
    {"The Hive", "geo.hivebedrock.network:19132"},
    {"CubeCraft Games", "mco.cubecraft.net:19132"},
    {"Lifeboat Network", "mco.lbsg.net:19132"},
    {"Mineville (InPVP)", "play.inpvp.net:19132"},
    {"Galaxite", "play.galaxite.net:19132"},
    {"Enchanted", "play.enchanted.gg:19132"},
    {"Zeqa", "zeqa.net:19132"},
};

std::string padRight(const std::string &value, size_t width) {
    return value.size() >= width ? value : value + std::string(width - value.size(), ' ');
}

std::optional<std::string> chooseFeaturedServer() {
    console::printLine();
    console::printHeading("Featured Servers:");
    for (size_t index = 0; index < kFeaturedServers.size(); ++index) {
        const auto &server = kFeaturedServers[index];
        console::printOption(std::to_string(index + 1), padRight(server.name, 20) + " " + server.address);
    }
    console::printOption("0", "Back");
    console::printLine();
    const auto choice = console::readChoice("Select a server", static_cast<int>(kFeaturedServers.size()));
    if (!choice || *choice <= 0) {
        return std::nullopt;
    }
    return kFeaturedServers[static_cast<size_t>(*choice - 1)].address;
}

std::optional<std::string> chooseRecentServer(const ServerHistory &history) {
    if (history.recentServers.empty()) {
        console::printLine("No recent servers saved.");
        console::readLine("Press Enter to go back");
        return std::nullopt;
    }
    console::printLine();
    console::printHeading("Recent Servers:");
    for (size_t index = 0; index < history.recentServers.size(); ++index) {
        console::printOption(std::to_string(index + 1), history.recentServers[index]);
    }
    console::printOption("0", "Back");
    console::printLine();
    const auto choice = console::readChoice("Select a server", static_cast<int>(history.recentServers.size()));
    if (!choice || *choice <= 0) {
        return std::nullopt;
    }
    return history.recentServers[static_cast<size_t>(*choice - 1)];
}

std::optional<std::string> chooseCustomServer() {
    for (;;) {
        const auto value = console::readLine("Enter host or host:port (0 to go back)");
        if (!value || *value == "0") {
            return std::nullopt;
        }
        if (const auto address = normalizeServerAddress(*value)) {
            return address;
        }
        console::printLine("Invalid address.");
    }
}

}

std::optional<std::string> normalizeServerAddress(const std::string &address) {
    if (address.empty()) {
        return std::nullopt;
    }
    try {
        return resolveServerTarget(address).address;
    } catch (const TargetRejected &) {
        return std::nullopt;
    }
}

std::optional<std::string> chooseMotd(const std::string &defaultMotd) {
    console::printHeading("Configure the server list MOTD:");
    const auto value = console::readLine("MOTD [" + defaultMotd + "]");
    if (!value) {
        return std::nullopt;
    }
    console::printLine();
    return value->empty() ? defaultMotd : *value;
}

std::optional<std::string> chooseServer(const ServerHistory &history) {
    for (;;) {
        console::printHeading("Select a server source:");
        console::printOption("1", "Featured Servers");
        console::printOption("2", "Recent Servers");
        console::printOption("3", "Custom Server");
        console::printOption("0", "Back");
        console::printLine();
        const auto choice = console::readChoice("Select an option", 3);
        if (!choice || *choice == 0) {
            return std::nullopt;
        }
        std::optional<std::string> selected;
        if (*choice == 1) {
            selected = chooseFeaturedServer();
        } else if (*choice == 2) {
            selected = chooseRecentServer(history);
        } else if (*choice == 3) {
            selected = chooseCustomServer();
        }
        if (selected) {
            return selected;
        }
        console::printLine();
    }
}

namespace {
std::optional<ResolvedTarget> chooseRealm(MinecraftAuthentication &authentication, const std::atomic<bool> &cancel) {
    console::printHeading("Realms:");
    console::printOption("1", "Your Realms");
    console::printOption("2", "Join by invite code or link");
    console::printOption("0", "Back");
    const auto choice = console::readChoice("Select an option", 2);
    if (!choice || *choice <= 0) return std::nullopt;
    if (*choice == 2) {
        const auto input = console::readLine("Enter Realm code or realms.gg link (0 to go back)");
        if (!input || *input == "0") return std::nullopt;
        const auto code = RealmsService::parseInvite(*input, true);
        if (code.empty()) throw TargetRejected("Invalid Realm invite code or link.");
        console::printLine("Connecting to Realm...");
        return resolveRealmByCode(code, authentication, &cancel);
    }
    if (*choice != 1) return std::nullopt;
    console::printLine("Loading Realms...");
    RealmsService service(authentication);
    service.setCancelFlag(&cancel);
    std::vector<RealmDescription> realms;
    std::string error;
    if (!service.requestRealms(realms, error)) throw TargetRejected("Could not load Realms: " + error);
    if (realms.empty()) {
        console::printLine("No Realms found. You can join one with an invite code or link.");
        return std::nullopt;
    }
    for (size_t index = 0; index < realms.size(); ++index) {
        const auto &realm = realms[index];
        console::printOption(std::to_string(index + 1), realm.mName + " - " + realm.mOwner +
            (realm.mExpired ? " (expired)" : ""));
    }
    console::printOption("0", "Back");
    const auto selected = console::readChoice("Select a Realm", static_cast<int>(realms.size()));
    if (!selected || *selected <= 0) return std::nullopt;
    const auto &realm = realms[static_cast<size_t>(*selected - 1)];
    if (realm.mExpired) throw TargetRejected("This Realm subscription has expired.");
    console::printLine("Connecting to Realm...");
    return resolveRealmById(realm.mId, authentication, &cancel);
}

std::optional<ResolvedTarget> chooseFriendWorld(MinecraftAuthentication &authentication, const std::atomic<bool> &cancel) {
    console::printLine("Loading friend worlds...");
    MultiplayerSessionDirectory directory(authentication);
    std::vector<MultiplayerWorld> worlds;
    std::string error;
    if (!directory.queryWorlds(worlds, error)) throw TargetRejected("Could not load friend worlds: " + error);
    if (cancel.load()) return std::nullopt;
    if (worlds.empty()) {
        console::printLine("No joinable friend worlds found.");
        return std::nullopt;
    }
    console::printHeading("Friend Worlds:");
    for (size_t index = 0; index < worlds.size(); ++index) {
        const auto &world = worlds[index];
        console::printOption(std::to_string(index + 1), world.mWorldName + " - " + world.mHostName +
            " (" + std::to_string(world.mMemberCount) + "/" + std::to_string(world.mMaxMemberCount) + ") " + world.mVersion);
    }
    console::printOption("0", "Back");
    const auto selected = console::readChoice("Select a world", static_cast<int>(worlds.size()));
    if (!selected || *selected <= 0) return std::nullopt;
    console::printLine("Connecting to friend world...");
    return resolveFriendByHandle(worlds[static_cast<size_t>(*selected - 1)].mHandleId, authentication, {}, &cancel);
}
}

std::optional<ConnectionSelection> chooseConnection(const ServerHistory &history,
        MinecraftAuthentication &authentication, const std::atomic<bool> &cancel) {
    while (!cancel.load()) {
        console::printHeading("Select a connection type:");
        console::printOption("1", "Realm");
        console::printOption("2", "Friend World");
        console::printOption("3", "Server");
        console::printOption("0", "Exit");
        const auto choice = console::readChoice("Select an option", 3);
        if (!choice || *choice == 0) return std::nullopt;
        try {
            std::optional<ResolvedTarget> target;
            if (*choice == 1) target = chooseRealm(authentication, cancel);
            else if (*choice == 2) target = chooseFriendWorld(authentication, cancel);
            else if (*choice == 3) {
                if (const auto server = chooseServer(history)) target = resolveServerTarget(*server);
            }
            if (target && !cancel.load()) return ConnectionSelection{std::move(*target), *choice == 3};
            if (!std::cin) return std::nullopt;
        } catch (const std::exception &error) {
            if (cancel.load()) return std::nullopt;
            console::printLine(std::string("Could not connect: ") + error.what());
        }
        console::printLine();
    }
    return std::nullopt;
}

}
