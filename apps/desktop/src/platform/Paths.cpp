#include "solar/desktop/platform/Paths.h"

#include <set>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#ifndef _WIN32
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace solar::desktop {

std::filesystem::path executableDirectory() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            break;
        }
        if (length < buffer.size()) {
            return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__APPLE__)
    std::vector<char> buffer(1024);
    uint32_t size = static_cast<uint32_t>(buffer.size());
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
        buffer.resize(size);
    }
    if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
        const std::filesystem::path path(buffer.data());
        std::error_code error;
        const auto executable = std::filesystem::canonical(path, error);
        return (error ? path : executable).parent_path();
    }
#else
    std::error_code error;
    const auto executable = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error) {
        return executable.parent_path();
    }
#endif
    return std::filesystem::current_path();
}

std::vector<std::string> localIPv4Addresses() {
#ifndef _WIN32
    ifaddrs *interfaces = nullptr;
    if (getifaddrs(&interfaces) != 0) {
        return {};
    }
    std::set<std::string> addresses;
    for (auto *interface = interfaces; interface != nullptr; interface = interface->ifa_next) {
        if (!interface->ifa_addr || interface->ifa_addr->sa_family != AF_INET ||
            !(interface->ifa_flags & IFF_UP) || (interface->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT))) {
            continue;
        }
        const auto *ipv4 = reinterpret_cast<const sockaddr_in *>(interface->ifa_addr);
        char address[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &ipv4->sin_addr, address, sizeof(address))) {
            addresses.emplace(address);
        }
    }
    freeifaddrs(interfaces);
    return {addresses.begin(), addresses.end()};
#else
    return {};
#endif
}

}
