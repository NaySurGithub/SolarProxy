#include "Network/Http/HttpClient.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

void check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
int main() {
    try {
        for (bool cancelRequest : {false, true}) {
            int listener = socket(AF_INET, SOCK_STREAM, 0);
            check(listener >= 0, "could not create local test socket");
            sockaddr_in address{}; address.sin_family = AF_INET; address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            check(bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0, "bind failed");
            check(listen(listener, 1) == 0, "listen failed");
            socklen_t length = sizeof(address); getsockname(listener, reinterpret_cast<sockaddr *>(&address), &length);
            std::atomic<bool> done{false}, cancelled{false};
            std::thread server([&] {
                int client = accept(listener, nullptr, nullptr);
                while (!done.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                if (client >= 0) close(client);
            });
            std::thread canceller([&] {
                if (cancelRequest) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); cancelled.store(true); }
            });
            HttpResponse response; std::string error;
            auto start = std::chrono::steady_clock::now();
            bool success = HttpClient::get("https://127.0.0.1:" + std::to_string(ntohs(address.sin_port)), {}, response,
                                          error, cancelRequest ? 5000 : 250, 1024, &cancelled);
            auto elapsed = std::chrono::steady_clock::now() - start;
            done.store(true); server.join(); canceller.join(); close(listener);
            check(!success, "stalled TLS handshake unexpectedly succeeded");
            check(elapsed < std::chrono::seconds(2), "TLS cancellation/deadline was not respected");
        }
        std::cout << "HTTP cancellation and TLS deadline tests passed\n";
        return 0;
    } catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
