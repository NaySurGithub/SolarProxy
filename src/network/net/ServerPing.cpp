#include "solar/network/net/ServerPing.h"

#include "solar/network/net/NetherNetEndpoint.h"

#include "solar/network/net/Target.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <array>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <random>
#include <stdexcept>

namespace solar {
namespace {

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
#endif

constexpr unsigned char kUnconnectedPing = 0x01;
constexpr unsigned char kUnconnectedPong = 0x1c;
constexpr std::array<unsigned char, 16> kOfflineMagic = {0x00, 0xff, 0xff, 0x00, 0xfe, 0xfe, 0xfe, 0xfe,
                                                         0xfd, 0xfd, 0xfd, 0xfd, 0x12, 0x34, 0x56, 0x78};
constexpr size_t kPongHeaderSize = 1 + 8 + 8 + 16 + 2;
constexpr size_t kMaximumDatagram = 2048;
const char *const kProbeHost = "8.8.8.8";
const char *const kProbePort = "80";

void initializeSockets() {
#ifdef _WIN32
    static std::once_flag initialized;
    std::call_once(initialized, [] {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
    });
#endif
}

class Socket {
public:
    Socket(int family, int type) : handle_(socket(family, type, 0)) {
        if (handle_ == kInvalidSocket) {
            throw std::runtime_error("Could not create a socket");
        }
    }

    ~Socket() {
#ifdef _WIN32
        closesocket(handle_);
#else
        close(handle_);
#endif
    }

    Socket(const Socket &) = delete;
    Socket &operator=(const Socket &) = delete;

    SocketHandle handle() const {
        return handle_;
    }

private:
    SocketHandle handle_;
};

struct AddressList {
    addrinfo *head = nullptr;

    ~AddressList() {
        if (head != nullptr) {
            freeaddrinfo(head);
        }
    }
};

void appendInt64(std::string &buffer, uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buffer.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

std::string pingPacket(uint64_t time, uint64_t guid) {
    std::string packet(1, static_cast<char>(kUnconnectedPing));
    appendInt64(packet, time);
    packet.append(reinterpret_cast<const char *>(kOfflineMagic.data()), kOfflineMagic.size());
    appendInt64(packet, guid);
    return packet;
}

bool waitReadable(SocketHandle handle, std::chrono::milliseconds timeout) {
#ifdef _WIN32
    WSAPOLLFD descriptor{};
    descriptor.fd = handle;
    descriptor.events = POLLRDNORM;
    return WSAPoll(&descriptor, 1, static_cast<INT>(timeout.count())) > 0;
#else
    pollfd descriptor{};
    descriptor.fd = handle;
    descriptor.events = POLLIN;
    return poll(&descriptor, 1, static_cast<int>(timeout.count())) > 0;
#endif
}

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

int toInt(const std::vector<std::string> &parts, size_t index) {
    return index < parts.size() ? std::atoi(parts[index].c_str()) : 0;
}

std::string at(const std::vector<std::string> &parts, size_t index) {
    return index < parts.size() ? parts[index] : std::string();
}

void applyAnnouncement(const std::string &announcement, ServerStatus &status) {
    const auto parts = split(announcement, ';');
    status.motd = at(parts, 1);
    status.version = at(parts, 3);
    status.playerCount = toInt(parts, 4);
    status.maxPlayers = toInt(parts, 5);
    status.subMotd = at(parts, 7);
}

std::string query(const Target &target, std::chrono::milliseconds timeout) {
    initializeSockets();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    AddressList addresses;
    const auto port = std::to_string(target.port);
    if (getaddrinfo(target.host.c_str(), port.c_str(), &hints, &addresses.head) != 0 || addresses.head == nullptr) {
        throw std::runtime_error("Could not resolve " + target.host);
    }
    const auto *address = addresses.head;
    Socket socket(address->ai_family, SOCK_DGRAM);
    std::mt19937_64 random(std::random_device{}());
    const auto packet = pingPacket(static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()),
                                   random());
    if (sendto(socket.handle(), packet.data(), static_cast<int>(packet.size()), 0, address->ai_addr,
               static_cast<int>(address->ai_addrlen)) < 0) {
        throw std::runtime_error("Could not send the ping");
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    char buffer[kMaximumDatagram];
    for (;;) {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0 || !waitReadable(socket.handle(), remaining)) {
            throw std::runtime_error("Server did not answer");
        }
        const auto received = recv(socket.handle(), buffer, sizeof(buffer), 0);
        if (received < static_cast<int>(kPongHeaderSize) || static_cast<unsigned char>(buffer[0]) != kUnconnectedPong ||
            std::memcmp(buffer + 17, kOfflineMagic.data(), kOfflineMagic.size()) != 0) {
            continue;
        }
        const size_t length = static_cast<size_t>(static_cast<unsigned char>(buffer[33]) << 8 |
                                                  static_cast<unsigned char>(buffer[34]));
        if (kPongHeaderSize + length > static_cast<size_t>(received)) {
            continue;
        }
        return std::string(buffer + kPongHeaderSize, length);
    }
}

}

ServerStatus pingServer(const std::string &address, std::chrono::milliseconds timeout) {
    ServerStatus status;
    status.address = address;
    try {
        const auto target = Target::parse(address, Transport::RakNet);
        const auto start = std::chrono::steady_clock::now();
        const auto announcement = query(target, timeout);
        status.latencyMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        status.online = true;
        applyAnnouncement(announcement, status);
    } catch (const std::exception &error) {
        status.online = false;
        status.error = error.what();
    }
    if (!status.online) {
        try {
            const auto start = std::chrono::steady_clock::now();
            std::optional<EndpointStatus> endpoint;
            if (address.find("://") != std::string::npos) {
                const auto target = Target::parse(address, Transport::NetherNet);
                endpoint = queryEndpoint(target.endpoint, static_cast<int>(timeout.count()));
            } else {
                const auto target = Target::parse(address, Transport::RakNet);
                if (auto probe = probeNetherNetEndpoint(target.host, target.port, static_cast<int>(timeout.count()))) {
                    endpoint = std::move(probe->status);
                }
            }
            if (endpoint) {
                status.latencyMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - start)
                                       .count();
                status.online = true;
                status.error.clear();
                status.motd = endpoint->name;
                status.subMotd = endpoint->level;
                status.version = endpoint->version;
                status.playerCount = endpoint->players;
                status.maxPlayers = endpoint->maxPlayers;
            }
        } catch (const std::exception &) {
        }
    }
    return status;
}

std::vector<ServerStatus> pingServers(const std::vector<std::string> &addresses, std::chrono::milliseconds timeout) {
    std::vector<std::future<ServerStatus>> pending;
    pending.reserve(addresses.size());
    for (const auto &address : addresses) {
        pending.push_back(std::async(std::launch::async, [address, timeout] {
            return pingServer(address, timeout);
        }));
    }
    std::vector<ServerStatus> results;
    results.reserve(pending.size());
    for (auto &future : pending) {
        results.push_back(future.get());
    }
    return results;
}

std::string localNetworkAddress() {
    try {
        initializeSockets();
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        AddressList addresses;
        if (getaddrinfo(kProbeHost, kProbePort, &hints, &addresses.head) != 0 || addresses.head == nullptr) {
            return {};
        }
        Socket socket(AF_INET, SOCK_DGRAM);
        if (connect(socket.handle(), addresses.head->ai_addr, static_cast<int>(addresses.head->ai_addrlen)) != 0) {
            return {};
        }
        sockaddr_in local{};
#ifdef _WIN32
        int length = sizeof(local);
#else
        socklen_t length = sizeof(local);
#endif
        if (getsockname(socket.handle(), reinterpret_cast<sockaddr *>(&local), &length) != 0) {
            return {};
        }
        char text[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text)) == nullptr) {
            return {};
        }
        return text;
    } catch (const std::exception &) {
        return {};
    }
}

}
