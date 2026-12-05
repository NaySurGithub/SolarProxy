#include "Network/Auth/LiveAuthentication.h"
#include "Network/Auth/AuthenticationUtils.h"
#include "Network/Auth/XboxLiveAuthentication.h"
#include "Network/Http/HttpClient.h"
#include <atomic>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
struct Reply { bool transport; int status; std::string body; HttpClient::Headers headers{}; };
std::vector<HttpClient::Headers> requestHeaders;
std::vector<Reply> script;
size_t calls = 0;
const std::atomic<bool> *expectedCancel = nullptr;
void check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
void replies(std::initializer_list<Reply> values) { script = values; calls = 0; requestHeaders.clear(); }
const Reply device{true, 200, R"({"user_code":"NEWCODE","device_code":"PRIVATE","verification_uri":"https://www.microsoft.com/link","interval":1,"expires_in":30})"};
const Reply token{true, 200, R"({"access_token":"new-token","refresh_token":"new-refresh","expires_in":3600})"};
}

bool HttpClient::post(const std::string &, const Headers &headers, const std::string &, HttpResponse &response,
                      std::string &error, int, const std::atomic<bool> *cancel) {
    check(cancel == expectedCancel, "authentication did not pass its cancellation flag to HTTP");
    check(calls < script.size(), "unexpected HTTP request");
    const auto reply = script[calls++];
    response.mStatus = reply.status;
    response.mBody = reply.body;
    response.mHeaders = reply.headers;
    requestHeaders.push_back(headers);
    if (!reply.transport) error = "temporary network failure";
    return reply.transport;
}
std::string HttpClient::encodeForm(const Headers &) { return {}; }
void XboxLiveAuthentication::updateServerTime(const HttpResponse &) {}

int main() {
    const auto cache = std::filesystem::temp_directory_path() / ("solar-auth-test-" + AuthenticationUtils::generateUuid() + ".json");
    try {
        {
            std::ofstream file(cache);
            file << "{\"access_token\":\"cached\",\"refresh_token\":\"refresh\",\"expiry\":"
                 << AuthenticationUtils::currentUnixTime() + 3600 << "}";
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), cache.string());
            LiveToken out; std::string error;
            replies({});
            check(auth.getToken(out, error) && out.mAccessToken == "cached" && calls == 0,
                  "cached login should not contact Microsoft");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), cache.string());
            auth.setDeviceCodeEnabled(false);
            LiveToken out; std::string error;
            bool issued = false;
            auth.setDeviceCodeDetailsCallback([&](const auto &, const auto &code, int expires, int interval) {
                issued = code == "NEWCODE" && expires == 30 && interval == 1;
            });
            replies({device, {true,400,R"({"error":"slow_down"})"}, token});
            auto start = std::chrono::steady_clock::now();
            check(auth.getToken(out, error, true), "explicit login failed after slow_down");
            check(issued && out.mAccessToken == "new-token" && calls == 3 && error.empty(), "explicit login reused cache or lost code metadata");
            check(std::chrono::steady_clock::now() - start >= std::chrono::seconds(7), "slow_down did not add five seconds");
        }
        {
            std::ofstream file(cache); file << R"({"refresh_token":"expired","expiry":1})";
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), cache.string());
            auth.setDeviceCodeEnabled(false);
            replies({{true,400,R"({"error":"invalid_grant"})"}});
            LiveToken out; std::string error;
            check(!auth.getToken(out,error) && calls == 1 && error.find("Sign in again") != std::string::npos,
                  "background refresh opened an invisible device-code login");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            replies({{false,0,""},device,token});
            check(auth.getToken(out,error,true) && calls == 3 && error.empty(), "initial connection failure was not retried");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            replies({device,{false,0,""},token});
            check(auth.getToken(out,error,true) && calls == 3 && error.empty(), "temporary polling failure discarded the code");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            replies({device,{true,400,R"({"error":"authorization_pending"})"},token});
            check(auth.getToken(out,error,true) && calls == 3, "pending authorization was treated as a failure");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            std::atomic<bool> cancel{false}; expectedCancel = &cancel; auth.setCancelFlag(&cancel);
            LiveToken out; std::string error; replies({device});
            std::thread stop([&] { std::this_thread::sleep_for(std::chrono::milliseconds(50)); cancel.store(true); });
            bool success = auth.getToken(out,error,true); stop.join();
            check(!success && calls == 1 && error.find("cancelled") != std::string::npos, "cancellation did not stop device polling");
            expectedCancel = nullptr;
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            auto withCookies = device;
            withCookies.headers = {{"Set-Cookie", "session=one; Path=/; Secure; HttpOnly"},
                                   {"set-cookie", "route=two; Expires=Wed, 21 Oct 2030 07:28:00 GMT"},
                                   {"set-cookie", "bad=value\r\nInjected: true"}};
            replies({withCookies, token});
            check(auth.getToken(out,error,true), "cookie session failed");
            const auto &headers = requestHeaders.at(1);
            const auto cookie = std::find_if(headers.begin(), headers.end(), [](const auto &h) { return h.first == "Cookie"; });
            check(cookie != headers.end() && cookie->second == "session=one; route=two", "device-session cookies were lost or included attributes");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            auto first = device;
            first.headers = {{"set-cookie", "session=old; Path=/"}};
            auto replacement = device;
            replacement.body = R"({"user_code":"REPLACEMENT","device_code":"SECOND","verification_uri":"https://www.microsoft.com/link","interval":1,"expires_in":30})";
            replacement.headers = {{"set-cookie", "session=new; Path=/"}};
            std::vector<std::string> codes;
            auth.setDeviceCodeDetailsCallback([&](const auto &, const auto &code, int, int) { codes.push_back(code); });
            replies({first,{true,400,R"({"error":"invalid_grant","error_description":"User interaction is required"})"},replacement,token});
            check(auth.getToken(out,error,true) && calls == 4 && error.empty(), "invalid grant did not recover with a fresh session");
            check(codes == std::vector<std::string>{"NEWCODE", "REPLACEMENT"}, "replacement code was not published");
            const auto &headers = requestHeaders.at(3);
            const auto cookie = std::find_if(headers.begin(), headers.end(), [](const auto &h) { return h.first == "Cookie"; });
            check(cookie != headers.end() && cookie->second == "session=new", "replacement reused rejected session cookies");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            const Reply rejected{true,400,R"({"error":"invalid_grant","error_description":"User interaction is required"})"};
            replies({device,rejected,device,rejected});
            check(!auth.getToken(out,error,true) && calls == 4 && error.find("invalid_grant") != std::string::npos,
                  "persistent rejection was retried indefinitely or lost its cause");
        }
        {
            LiveAuthentication auth(XboxLiveConfig::android(), "");
            LiveToken out; std::string error;
            replies({device,{true,400,R"({"error":"authorization_declined"})"}});
            check(!auth.getToken(out,error,true) && calls == 2, "user refusal unexpectedly restarted sign-in");
        }
        std::filesystem::remove(cache);
        std::cout << "Live authentication regression tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::filesystem::remove(cache);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
