#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"
#include "solar/interface/module/WaypointStore.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr const char *kBeamIdentifier = "solar:beam";
constexpr float kNameHeight = 2.4f;
constexpr float kNameScale = 1.2f;
constexpr float kBeamScale = 1.0f;
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;
const uint32_t kNameColor = argb(255, 221, 85);

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

double distance(const Position &from, const Vector3f &to) {
    return std::sqrt((from.x - to.x) * (from.x - to.x) + (from.y - to.y) * (from.y - to.y) +
                     (from.z - to.z) * (from.z - to.z));
}

std::string formatted(const char *format, double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), format, value);
    return buffer;
}

EntityDataEntry entry(int32_t id, EntityDataFormat format) {
    EntityDataEntry data;
    data.mId = id;
    data.mFormat = format;
    return data;
}

class Waypoints final : public Module {
public:
    Waypoints()
        : Module({"waypoints", "Waypoints", ModuleCategory::Visual, "Save and manage named places.", false, {"wp"}}),
          beacon_(toggle("beacon", "Beacon", true)), showDistance_(toggle("show_distance", "Show Distance", false)) {
        setUsages({"add <name...>", "remove <name...>", "list", "clear"});
    }

    void onDisable(ModuleContext &context) override {
        removeBeams(context);
    }

    void onSettingsChanged(ModuleContext &context) override {
        removeBeams(context);
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto entries = visible(context);
        if (entries.empty() || !beacon_.value()) {
            removeBeams(context);
        }
        if (entries.empty()) {
            return;
        }
        const auto &player = context.world().player();
        for (const auto &waypoint : entries) {
            const auto key = waypoint.server + "|" + std::to_string(waypoint.dimension) + "|" + waypoint.name;
            if (beacon_.value() && spawned_.count(key) == 0) {
                const auto runtimeId = nextBeamId(context);
                spawned_[key] = runtimeId;
                spawnBeam(context, runtimeId, waypoint);
            }
            std::string label = waypoint.name;
            if (showDistance_.value()) {
                label += " " + chat::gray() + formatted("%.0fm", distance(waypoint.position, player.position));
            }
            const Vector3f location{static_cast<float>(waypoint.position.x),
                                    static_cast<float>(waypoint.position.y) + kNameHeight,
                                    static_cast<float>(waypoint.position.z)};
            auto &shape = canvas.text("waypoint:" + key, location, label, kNameColor);
            shape.scale = kNameScale;
            shape.showBackface = true;
            shape.showTextBackface = true;
        }
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        const auto &action = arguments.front();
        std::string name;
        for (size_t index = 1; index < arguments.size(); ++index) {
            name += (name.empty() ? "" : " ") + arguments[index];
        }
        name = trimmed(name);
        auto &store = context.waypoints();
        const auto server = context.serverAddress();
        const int dimension = context.world().player().dimensionId;
        if (action == "add") {
            if (name.empty()) {
                context.message(chat::red() + tr(context, "Usage: .wp add <name>"));
                return true;
            }
            const auto &position = context.world().player().position;
            if (!store.add({name, server, dimension, {position.x, position.y, position.z}})) {
                context.message(chat::red() + tr(context, "A waypoint with that name already exists here."));
                return true;
            }
            context.message(chat::green() +
                            trf(context, "Saved waypoint {0}.", {chat::code('6') + name + chat::green()}));
            return true;
        }
        if (action == "remove") {
            if (!store.remove(server, dimension, name)) {
                context.message(chat::red() +
                                trf(context, "No waypoint named {0} here.", {chat::code('6') + name + chat::red()}));
                return true;
            }
            removeBeams(context);
            context.message(chat::green() +
                            trf(context, "Removed waypoint {0}.", {chat::code('6') + name + chat::green()}));
            return true;
        }
        if (action == "list") {
            const auto &position = context.world().player().position;
            std::string lines;
            for (const auto &waypoint : store.entries()) {
                if (waypoint.server != server) {
                    continue;
                }
                lines += "\n" + chat::code('6') + waypoint.name + chat::gray() + " (" +
                         std::to_string(static_cast<int>(waypoint.position.x)) + ", " +
                         std::to_string(static_cast<int>(waypoint.position.y)) + ", " +
                         std::to_string(static_cast<int>(waypoint.position.z)) + ") " + chat::code('8') + "\xC2\xB7 " +
                         chat::gray() + formatted("%.1fm", distance(waypoint.position, position));
            }
            if (lines.empty()) {
                context.message(chat::gray() + tr(context, "No waypoints saved for this server."));
                return true;
            }
            context.message(chat::code('6') + tr(context, "Waypoints") + chat::gray() + ":" + lines);
            return true;
        }
        if (action == "clear") {
            const auto cleared = store.clear(server);
            if (cleared > 0) {
                removeBeams(context);
            }
            context.message(chat::green() + trf(context, "Cleared {0} waypoints.",
                                                {chat::code('6') + std::to_string(cleared) + chat::green()}));
            return true;
        }
        return false;
    }

private:
    ToggleSetting &beacon_;
    ToggleSetting &showDistance_;
    std::map<std::string, uint64_t> spawned_;

    static std::vector<Waypoint> visible(ModuleContext &context) {
        const auto server = context.serverAddress();
        const int dimension = context.world().player().dimensionId;
        std::vector<Waypoint> result;
        for (const auto &waypoint : context.waypoints().entries()) {
            if (waypoint.server == server && waypoint.dimension == dimension) {
                result.push_back(waypoint);
            }
        }
        return result;
    }

    uint64_t nextBeamId(ModuleContext &context) const {
        const uint64_t self = context.world().player().runtimeId;
        uint64_t id = (uint64_t{1} << 46) | (static_cast<uint64_t>(spawned_.size()) << 32) | (self & 0xffffff);
        while (id == self) {
            ++id;
        }
        return id;
    }

    static void spawnBeam(ModuleContext &context, uint64_t runtimeId, const Waypoint &waypoint) {
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(runtimeId);
        actor.mRuntimeActorId = static_cast<int64_t>(runtimeId);
        actor.mIdentifier = kBeamIdentifier;
        actor.mPosition = {static_cast<float>(waypoint.position.x), static_cast<float>(waypoint.position.y),
                           static_cast<float>(waypoint.position.z)};
        auto flags = entry(kEntityFlagsKey, EntityDataFormat::Long);
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        auto flagsTwo = entry(kEntityFlagsTwoKey, EntityDataFormat::Long);
        flagsTwo.mLongValue = 0;
        auto playerFlags = entry(kEntityPlayerFlagsKey, EntityDataFormat::Byte);
        playerFlags.mByteValue = 0;
        auto scale = entry(kEntityScaleKey, EntityDataFormat::Float);
        scale.mFloatValue = kBeamScale;
        auto width = entry(kEntityWidthKey, EntityDataFormat::Float);
        width.mFloatValue = 0.0f;
        auto height = entry(kEntityHeightKey, EntityDataFormat::Float);
        height.mFloatValue = 0.0f;
        actor.mMetadata.mEntries = {flags, flagsTwo, playerFlags, scale, width, height};
        context.sendToPlayer(actor);
    }

    void removeBeams(ModuleContext &context) {
        for (const auto &[key, runtimeId] : spawned_) {
            RemoveActorPacket remove;
            remove.mUniqueActorId = static_cast<int64_t>(runtimeId);
            context.sendToPlayer(remove);
        }
        spawned_.clear();
    }
};

SOLAR_MODULE(Waypoints);

}
}
