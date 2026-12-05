#include "solar/core/ChatStyle.h"
#include "solar/core/Hash.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/form/MenuForm.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"
#include "solar/services/website/WebsiteClient.h"

#include "Core/Json/Json.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int32_t kCosmeticsBase = 19600;
constexpr uint32_t kSuns = 1;
constexpr uint32_t kAngelWings = 2;
constexpr uint32_t kDemonWings = 4;
constexpr uint32_t kButterflyWings = 8;
constexpr auto kLookupInterval = std::chrono::seconds(2);
constexpr auto kRefreshAfter = std::chrono::minutes(5);
constexpr size_t kLookupBatch = 50;
constexpr auto kPresenceInterval = std::chrono::seconds(60);

const std::vector<std::pair<std::string, uint32_t>> kCosmeticBits{
    {"suns", kSuns}, {"wings_angel", kAngelWings}, {"wings_demon", kDemonWings}, {"wings_butterfly", kButterflyWings}};

const std::vector<std::pair<std::string, uint32_t>> kWings{
    {"None", 0}, {"Angel", kAngelWings}, {"Demon", kDemonWings}, {"Butterfly", kButterflyWings}};

std::vector<std::string> wingNames() {
    std::vector<std::string> names;
    for (const auto &[name, bit] : kWings) names.push_back(name);
    return names;
}

uint32_t bitsOf(const std::vector<std::string> &names) {
    uint32_t bits = 0;
    for (const auto &name : names) {
        for (const auto &[id, bit] : kCosmeticBits) {
            if (name == id) bits |= bit;
        }
    }
    return bits;
}

std::string websiteUrl() {
    const char *configured = std::getenv("SOLAR_WEBSITE_URL");
    return configured != nullptr && *configured != '\0' ? configured : kDefaultWebsiteUrl;
}

class CosmeticsDirectory {
public:
    static CosmeticsDirectory &instance() {
        static auto *directory = new CosmeticsDirectory();
        return *directory;
    }

    std::optional<uint32_t> bits(const std::string &xuid) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = known_.find(xuid);
        if (found != known_.end() && Clock::now() - found->second.fetchedAt < kRefreshAfter) {
            return found->second.bits;
        }
        if (pending_.insert(xuid).second) wake_.notify_one();
        if (found != known_.end()) return found->second.bits;
        return std::nullopt;
    }

    void setSession(std::string authorization, std::string server) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (server != server_) {
            known_.clear();
            pending_.clear();
        }
        authorization_ = std::move(authorization);
        server_ = std::move(server);
        if (!pending_.empty()) wake_.notify_one();
    }

private:
    struct Known {
        uint32_t bits = 0;
        Clock::time_point fetchedAt;
    };

    CosmeticsDirectory() {
        std::thread([this] { run(); }).detach();
    }

    void run() {
        const WebsiteClient client(websiteUrl(), {});
        for (;;) {
            std::vector<std::string> lookups;
            std::string authorization;
            std::string server;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return !pending_.empty() && !authorization_.empty(); });
                authorization = authorization_;
                server = server_;
                for (auto it = pending_.begin(); it != pending_.end() && lookups.size() < kLookupBatch;) {
                    lookups.push_back(*it);
                    it = pending_.erase(it);
                }
            }
            if (!lookups.empty()) {
                lookup(client, authorization, server, lookups);
            }
            std::this_thread::sleep_for(kLookupInterval);
        }
    }

    void lookup(const WebsiteClient &client, const std::string &authorization, const std::string &server,
                const std::vector<std::string> &xuids) {
        std::string query;
        for (const auto &xuid : xuids) {
            query += (query.empty() ? "" : ",") + WebsiteClient::escapePath(xuid);
        }
        std::map<std::string, uint32_t> found;
        bool succeeded = false;
        try {
            const auto response = client.get("/api/cosmetics?server=" + server + "&xuids=" + query,
                                             {{"Authorization", authorization}}, 256 * 1024);
            const auto root = response.mStatus == 200 ? json::parse(response.mBody) : nullptr;
            const auto *players = root == nullptr ? nullptr : root->get("cosmetics");
            if (players != nullptr && players->isObject()) {
                succeeded = true;
                for (const auto &[xuid, value] : players->mObject) {
                    std::vector<std::string> names;
                    if (value != nullptr && value->isArray()) {
                        for (const auto &name : value->mArray) names.push_back(name->string());
                    }
                    found[xuid] = bitsOf(names);
                }
            }
        } catch (const std::exception &) {
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const auto now = Clock::now();
        for (const auto &xuid : xuids) {
            if (!succeeded) {
                known_.try_emplace(xuid, Known{0, now});
                continue;
            }
            const auto bits = found.find(xuid);
            known_[xuid] = {bits == found.end() ? 0u : bits->second, now};
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::unordered_map<std::string, Known> known_;
    std::set<std::string> pending_;
    std::string authorization_;
    std::string server_;
};

std::string serverId(const std::string &address) {
    std::string normalized;
    for (const char character : address) normalized += static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return hash::toHex(hash::sha256("solar-cosmetics:" + normalized));
}

void reportPresence(const std::string &authorization, const std::string &server) {
    try {
        const WebsiteClient client(websiteUrl(), {});
        client.postJson("/api/cosmetics/presence", "{\"server\":\"" + server + "\"}", {{"Authorization", authorization}});
    } catch (const std::exception &) {
    }
}

bool publishCosmetics(const std::string &authorization, const std::string &xuid, uint32_t bits) {
    std::string list = "[";
    for (const auto &[id, bit] : kCosmeticBits) {
        if (bits & bit) list += std::string(list.size() > 1 ? "," : "") + "\"" + id + "\"";
    }
    list += "]";
    try {
        const WebsiteClient client(websiteUrl(), {});
        const auto response = client.postJson("/api/cosmetics/" + WebsiteClient::escapePath(xuid),
                                              "{\"cosmetics\":" + list + "}", {{"Authorization", authorization}});
        return response.mStatus == 200;
    } catch (const std::exception &) {
        return false;
    }
}

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

class Cosmetics final : public Module {
public:
    Cosmetics()
        : Module({"cosmetics", "Cosmetics", ModuleCategory::Visual,
                  "Solar cosmetics: wear them, and see the ones other Solar players wear.", true}),
          suns_(toggle("suns", "Orbiting Suns", false)),
          wings_(choice("wings", "Wings", wingNames(), "None")),
          visible_(toggle("visible", "Visible To Others", false)),
          published_(text("published", "Published", "0", 8)) {
        suns_.setHint("Three Solar suns circle around you");
        wings_.setHint("Wings on your back: they beat as you walk and open in the air");
        visible_.setHint("Warning: tells the Solar website which server you play on. Off: only you see yours");
        published_.hideFromForm();
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            const auto marked = marks_.find(static_cast<uint64_t>(packet.mRuntimeActorId));
            if (marked == marks_.end()) return;
            for (auto &entry : packet.mMetadata.mEntries) {
                if (entry.mId == kEntityMarkVariantKey && entry.mIntValue != marked->second) {
                    entry.mIntValue = marked->second;
                    event.markModified();
                }
            }
        });
    }

    ~Cosmetics() override {
        if (worker_.valid()) worker_.wait();
    }

    void onEnable(ModuleContext &) override {
        marks_.clear();
        presenceAt_.reset();
        visibleSeen_ = visible_.value();
        warning_ = false;
    }

    void onSettingsChanged(ModuleContext &context) override {
        if (visible_.value() && !visibleSeen_ && !warning_) {
            warning_ = true;
            MenuForm menu(chat::red() + tr(context, "Warning"));
            menu.body(chat::red() + tr(context, "Visible To Others shares your cosmetics with other Solar players.") +
                      "\n\n" + chat::white() +
                      tr(context, "To do that, Solar tells its website which server you are on, every minute, with "
                                  "your Xbox account.") +
                      "\n\n" + chat::gray() + "- " +
                      tr(context, "Any Solar player on the same server sees your cosmetics, a server admin playing "
                                  "with Solar included.") +
                      "\n- " + tr(context, "That can tell them you use Solar.") + "\n- " +
                      tr(context, "Servers themselves never see it: nothing changes in what you send them.") +
                      "\n\n" + chat::white() + tr(context, "Leave it off to keep your cosmetics to yourself."));
            menu.button(chat::red() + tr(context, "I understand, show them")).button(tr(context, "Keep them hidden"));
            context.showMenu(menu, [this, &context](size_t button) {
                warning_ = false;
                if (button == 0) {
                    visibleSeen_ = true;
                    return;
                }
                if (auto *host = context.moduleHost()) host->setSetting(*this, visible_, "false");
                visibleSeen_ = false;
            });
            return;
        }
        if (!visible_.value()) visibleSeen_ = false;
    }

    void onDisable(ModuleContext &context) override {
        for (const auto &[runtimeId, mark] : marks_) {
            setMark(context, runtimeId, 0);
        }
        marks_.clear();
    }

    void onTick(ModuleContext &context) override {
        if (++ticks_ % 10 != 0) return;
        sync(context);
        auto &directory = CosmeticsDirectory::instance();
        const auto &world = context.world();
        const auto selfRuntime = world.player().runtimeId;

        std::unordered_map<int64_t, std::string> xuids;
        for (const auto &entry : world.listEntries()) {
            if (!entry.mXuid.empty()) xuids[entry.mActorId] = entry.mXuid;
        }
        std::unordered_map<uint64_t, int32_t> wanted;
        for (const auto &[runtimeId, entity] : world.entities()) {
            if (!entity.isPlayer() || runtimeId == selfRuntime) continue;
            const auto xuid = xuids.find(entity.uniqueId);
            if (xuid == xuids.end()) continue;
            const auto bits = directory.bits(xuid->second);
            if (bits && *bits != 0) wanted[runtimeId] = kCosmeticsBase + static_cast<int32_t>(*bits);
        }
        if (worn() != 0 && selfRuntime != 0 && !moduleEnabled(context, "aim_assist")) {
            wanted[selfRuntime] = kCosmeticsBase + static_cast<int32_t>(worn());
        }

        for (auto it = marks_.begin(); it != marks_.end();) {
            if (wanted.count(it->first) == 0) {
                if (world.entity(it->first) != nullptr || it->first == selfRuntime) setMark(context, it->first, 0);
                it = marks_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto &[runtimeId, mark] : wanted) {
            const auto current = marks_.find(runtimeId);
            if (current != marks_.end() && current->second == mark) continue;
            setMark(context, runtimeId, mark);
            marks_[runtimeId] = mark;
        }
    }

private:
    struct WorkResult {
        std::optional<std::string> authorization;
        std::string server;
        std::optional<uint32_t> published;
    };

    uint32_t worn() const {
        uint32_t bits = suns_.value() ? kSuns : 0;
        for (const auto &[name, bit] : kWings) {
            if (name == wings_.value()) bits |= bit;
        }
        return bits;
    }

    uint32_t publishedBits() const {
        try {
            return static_cast<uint32_t>(std::stoul(published_.value()));
        } catch (const std::exception &) {
            return 0;
        }
    }

    void sync(ModuleContext &context) {
        if (worker_.valid()) {
            if (worker_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            const auto result = worker_.get();
            if (result.authorization) CosmeticsDirectory::instance().setSession(*result.authorization, result.server);
            if (result.published) {
                if (auto *host = context.moduleHost()) host->setSetting(*this, published_, std::to_string(*result.published));
            }
        }
        const auto &self = context.world().selfListEntry();
        if (!self || self->mXuid.empty()) return;
        const auto now = Clock::now();
        const auto server = serverId(context.serverAddress());
        if (!visible_.value() || !visibleSeen_ || warning_) {
            if (publishedBits() == 0) return;
        }
        const bool presenceDue = (visible_.value() && visibleSeen_ && !warning_) && (!presenceAt_ || now - *presenceAt_ > kPresenceInterval || server != lastServer_);
        const uint32_t wanted = visible_.value() && visibleSeen_ && !warning_ ? worn() : 0;
        const bool publishDue = wanted != publishedBits();
        if (!presenceDue && !publishDue) return;
        if (presenceDue) presenceAt_ = now;
        lastServer_ = server;
        worker_ = std::async(std::launch::async, [&context, xuid = self->mXuid, server, wanted, presenceDue, publishDue] {
            WorkResult result;
            result.server = server;
            result.authorization = context.xboxAuthorization();
            if (!result.authorization) return result;
            if (presenceDue) reportPresence(*result.authorization, server);
            if (publishDue && publishCosmetics(*result.authorization, xuid, wanted)) result.published = wanted;
            return result;
        });
    }

    static void setMark(ModuleContext &context, uint64_t runtimeId, int32_t mark) {
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        data.mMetadata.mEntries = {intEntry(kEntityMarkVariantKey, mark)};
        context.sendToPlayer(data);
    }

    ToggleSetting &suns_;
    ChoiceSetting &wings_;
    ToggleSetting &visible_;
    TextSetting &published_;
    std::future<WorkResult> worker_;
    std::optional<Clock::time_point> presenceAt_;
    std::string lastServer_;
    std::unordered_map<uint64_t, int32_t> marks_;
    bool visibleSeen_ = false;
    bool warning_ = false;
    uint64_t ticks_ = 0;
};

SOLAR_MODULE(Cosmetics);

}
}
