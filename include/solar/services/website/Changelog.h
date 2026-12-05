#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solar {

struct ChangelogEntry {
    std::string version;
    std::string date;
    std::vector<std::string> features;
    std::vector<std::string> fixes;
};

class Changelog {
public:
    struct State;

    static Changelog &instance();

    ~Changelog();

    Changelog(const Changelog &) = delete;
    Changelog &operator=(const Changelog &) = delete;

    void configure(const std::string &websiteUrl);
    void prefetch();

    std::optional<std::string> cachedMessage(const std::string &language = "en");
    std::optional<std::string> latestVersion();
    std::optional<std::string> updateAvailable(const std::string &currentVersion);

    static int compareVersions(const std::string &left, const std::string &right);

private:
    Changelog();

    std::shared_ptr<State> state_;
};

}
