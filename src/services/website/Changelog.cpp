#include "solar/services/website/Changelog.h"

#include "solar/core/ChatStyle.h"
#include "solar/core/I18n.h"
#include "solar/services/website/WebsiteClient.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace solar {
namespace {

constexpr std::chrono::minutes kRefreshInterval{30};
constexpr std::chrono::minutes kRetryDelay{2};
constexpr size_t kMaximumPayload = 1024 * 1024;
constexpr size_t kMaximumEntries = 200;
constexpr size_t kMaximumLines = 40;
constexpr size_t kMaximumLineLength = 300;
constexpr int kHttpOk = 200;
const std::string kSection = "\xC2\xA7";

std::string cleanLine(const std::string &value) {
    std::string cleaned;
    for (size_t index = 0; index < value.size(); ++index) {
        const auto character = static_cast<unsigned char>(value[index]);
        if (value.compare(index, kSection.size(), kSection) == 0) {
            index += kSection.size() - 1;
            continue;
        }
        if (character < 0x20 || character == 0x7f) {
            continue;
        }
        cleaned += static_cast<char>(character);
    }
    const auto first = cleaned.find_first_not_of(' ');
    if (first == std::string::npos) {
        return {};
    }
    cleaned = cleaned.substr(first, cleaned.find_last_not_of(' ') - first + 1);
    return cleaned.size() > kMaximumLineLength ? cleaned.substr(0, kMaximumLineLength) : cleaned;
}

std::vector<std::string> cleanLines(const json::Value *array) {
    std::vector<std::string> lines;
    if (array == nullptr || !array->isArray()) {
        return lines;
    }
    for (const auto &item : array->mArray) {
        if (lines.size() == kMaximumLines) {
            break;
        }
        if (const auto line = cleanLine(item->string()); !line.empty()) {
            lines.push_back(line);
        }
    }
    return lines;
}

std::string field(const json::Value &entry, const char *key) {
    const auto *value = entry.get(key);
    return value == nullptr ? std::string() : cleanLine(value->string());
}

}

struct Changelog::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::string websiteUrl;
    std::vector<ChangelogEntry> entries;
    bool settled = false;
    bool started = false;
    bool stopping = false;

    std::vector<ChangelogEntry> fetch();
    std::string format(const std::string &language) const;
};

namespace {

void runChangelog(const std::shared_ptr<Changelog::State> &state);

}

Changelog &Changelog::instance() {
    static Changelog changelog;
    return changelog;
}

Changelog::Changelog() : state_(std::make_shared<State>()) {
}

Changelog::~Changelog() {
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->stopping = true;
    }
    state_->wake.notify_all();
}

void Changelog::configure(const std::string &websiteUrl) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->websiteUrl = websiteUrl;
}

void Changelog::prefetch() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->started) {
        return;
    }
    state_->started = true;
    std::thread([state = state_] {
        runChangelog(state);
    }).detach();
}

namespace {

void runChangelog(const std::shared_ptr<Changelog::State> &state) {
    for (;;) {
        std::vector<ChangelogEntry> entries;
        bool succeeded = false;
        try {
            entries = state->fetch();
            succeeded = !entries.empty();
        } catch (const std::exception &) {
            succeeded = false;
        }
        std::unique_lock<std::mutex> lock(state->mutex);
        if (state->stopping) {
            return;
        }
        if (succeeded) {
            state->entries = std::move(entries);
        }
        state->settled = true;
        if (state->wake.wait_for(lock, succeeded ? kRefreshInterval : kRetryDelay, [&state] {
                return state->stopping;
            })) {
            return;
        }
    }
}

}

std::vector<ChangelogEntry> Changelog::State::fetch() {
    std::string url;
    {
        std::lock_guard<std::mutex> lock(mutex);
        url = websiteUrl;
    }
    if (url.empty()) {
        const char *fromEnvironment = std::getenv("SOLAR_WEBSITE_URL");
        url = fromEnvironment != nullptr && *fromEnvironment != '\0' ? fromEnvironment : kDefaultWebsiteUrl;
    }
    const WebsiteClient website(url, {});
    const auto response = website.get("/api/changelog", {{"Accept", "application/json"}}, kMaximumPayload);
    if (response.mStatus != kHttpOk) {
        throw std::runtime_error("Changelog returned HTTP " + std::to_string(response.mStatus));
    }
    const auto root = json::parse(response.mBody);
    if (root == nullptr) {
        throw std::runtime_error("Changelog is not valid JSON");
    }
    const json::Value *list = root->isArray() ? root.get() : root->get("entries");
    if (list == nullptr || !list->isArray()) {
        throw std::runtime_error("Changelog has no entries");
    }
    std::vector<ChangelogEntry> parsed;
    for (const auto &item : list->mArray) {
        if (parsed.size() == kMaximumEntries) {
            break;
        }
        if (!item->isObject()) {
            continue;
        }
        ChangelogEntry entry;
        entry.version = field(*item, "version");
        entry.date = field(*item, "date");
        if (entry.version.empty() || entry.date.empty()) {
            continue;
        }
        entry.features = cleanLines(item->get("features"));
        entry.fixes = cleanLines(item->get("fixes"));
        parsed.push_back(std::move(entry));
    }
    std::stable_sort(parsed.begin(), parsed.end(), [](const ChangelogEntry &left, const ChangelogEntry &right) {
        return left.date > right.date;
    });
    return parsed;
}

std::string Changelog::State::format(const std::string &language) const {
    if (entries.empty()) {
        return chat::prefixed(chat::info(i18n::translate(language, "The changelog could not be fetched right now.")));
    }
    const auto &entry = entries.front();
    const auto bold = chat::code('l');
    const auto header = bold + chat::accent() + i18n::format(i18n::translate(language, "Changelog v{0}"), {entry.version}) +
                        chat::reset() + " " + chat::gray() + "(" + entry.date + ")";
    std::string text = header;
    if (!entry.features.empty()) {
        text += "\n" + bold + chat::green() + i18n::translate(language, "FEATURES") + chat::reset();
        for (const auto &feature : entry.features) {
            text += "\n" + chat::gray() + "- " + chat::white() + feature;
        }
    }
    if (!entry.fixes.empty()) {
        text += "\n" + bold + chat::red() + i18n::translate(language, "FIXES") + chat::reset();
        for (const auto &fix : entry.fixes) {
            text += "\n" + chat::gray() + "- " + chat::white() + fix;
        }
    }
    return text + "\n" + chat::prefixed(header);
}

std::optional<std::string> Changelog::cachedMessage(const std::string &language) {
    prefetch();
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (!state_->settled) {
        return std::nullopt;
    }
    return state_->format(language);
}

std::optional<std::string> Changelog::latestVersion() {
    prefetch();
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (!state_->settled || state_->entries.empty()) {
        return std::nullopt;
    }
    return state_->entries.front().version;
}

std::optional<std::string> Changelog::updateAvailable(const std::string &currentVersion) {
    const auto latest = latestVersion();
    if (!latest || compareVersions(*latest, currentVersion) <= 0) {
        return std::nullopt;
    }
    return latest;
}

int Changelog::compareVersions(const std::string &left, const std::string &right) {
    auto parts = [](std::string value) {
        std::vector<int> numbers;
        if (!value.empty() && (value.front() == 'v' || value.front() == 'V')) {
            value.erase(0, 1);
        }
        size_t start = 0;
        for (;;) {
            const auto end = value.find('.', start);
            numbers.push_back(std::atoi(value.substr(start, end == std::string::npos ? std::string::npos : end - start).c_str()));
            if (end == std::string::npos) {
                return numbers;
            }
            start = end + 1;
        }
    };
    const auto a = parts(left);
    const auto b = parts(right);
    for (size_t index = 0; index < std::max(a.size(), b.size()); ++index) {
        const int x = index < a.size() ? a[index] : 0;
        const int y = index < b.size() ? b[index] : 0;
        if (x != y) {
            return x > y ? 1 : -1;
        }
    }
    return 0;
}

}
