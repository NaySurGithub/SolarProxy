#include "solar/core/ChatStyle.h"
#include "solar/game/pathfinding/PathfindController.h"
#include "solar/game/pathfinding/PathfindSafety.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/World.h"
#include "solar/interface/command/CommandDispatcher.h"
#include "solar/interface/module/ModuleForm.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/ServerCamera.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/TextPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;
constexpr float kMaximumDrop = 3.0f;
constexpr size_t kMaximumNodes = 12000;
constexpr double kFollowDistance = 2.0;
constexpr double kMaximumDistance = 256.0;
constexpr std::chrono::milliseconds kRepathInterval{750};
constexpr std::chrono::seconds kStuckTimeout{15};
constexpr bool kStatusHud = false;
const char *const kProtectedBlocks = "chest,trapped_chest,barrel,ender_chest,shulker_box";
const char *const kPlacementBlocks = "cobblestone,dirt,netherrack";
constexpr int32_t kHandMarkVariant = 19528;
constexpr int kSwingTicks = 5;
constexpr int kCameraHoldTicks = 30;
constexpr CameraTransition kBreakLook{0.15f, CameraEase::Linear};
const std::string kHighlightIdentifier = "solar:highlight_cube";
constexpr uint64_t kHighlightIdBase = (uint64_t{1} << 47) | (uint64_t{1} << 35);
constexpr int64_t kNoAiFlag = int64_t{1} << 16;
constexpr int64_t kSilentFlag = int64_t{1} << 17;

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string{} : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::vector<std::string> blockList(const std::string &text) {
    std::vector<std::string> result;
    std::istringstream stream(text);
    std::string item;
    while (std::getline(stream, item, ',')) {
        item = trimmed(item);
        if (item.empty()) continue;
        std::string error;
        const auto parsed = parsePathfindCommand({"mine", item}, error);
        if (!parsed) throw std::invalid_argument("Invalid block list: " + error);
        if (std::find(result.begin(), result.end(), parsed->request.target) == result.end()) result.push_back(parsed->request.target);
    }
    return result;
}

class Pathfind final : public Module {
public:
    Pathfind()
        : Module({"pathfind", "Pathfind", ModuleCategory::Movement,
                  "Navigates to coordinates, follows players, mines blocks, explores or patrols waypoints.", false, {"pf"}}),
          mode_(choice("mode", "Mode", {"GoTo", "Follow", "Mine", "Chop", "Explore", "Patrol"}, "GoTo")),
          target_(text("target", "Target", "", 512)),
          sprint_(toggle("sprint", "Sprint", true)),
          breaking_(toggle("breaking", "Break Blocks", false)),
          placement_(toggle("placement", "Place Blocks", false)) {
        setForm("Pick a Mode, then fill Target:\n"
                "- Go To: X Y Z, or a waypoint name\n"
                "- Follow: a player name (empty = nearest player)\n"
                "- Mine: a block such as diamond_ore, or X Y Z\n"
                "- Chop: leave empty, it fells the trees around you\n"
                "- Explore: north, south, east, west, or X Y Z\n"
                "- Patrol: waypoint names separated by commas\n"
                "Mine and Chop need Break Blocks.", false);
        target_.setHint("What the mode goes to: X Y Z, a waypoint, a player, a block or a direction. Empty for Chop.");
        setUsages({"goto <x> <y> <z>", "waypoint <name...>", "follow <player...>", "mine <block...>", "chop",
                   "explore <direction...>", "patrol <waypoints...>", "pause", "resume", "stop", "status"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            controller_.onInput(event.context(), packet);
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &event) { resetWorld(event.context()); });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &event) { resetWorld(event.context()); });
        onServerPacket<RespawnPacket>([this](RespawnPacket &packet, PacketEvent &event) {
            if (packet.mState == RespawnPacket::State::ServerReady &&
                (packet.mRuntimeActorId == 0 || packet.mRuntimeActorId == event.context().world().player().runtimeId)) {
                resetWorld(event.context());
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        if (!configuring_ && !startConfigured(context) && context.moduleHost()) context.moduleHost()->setEnabled(*this, false);
    }

    void onDisable(ModuleContext &context) override {
        releaseCamera(context);
        highlight(context, std::nullopt);
        if (controller_.active() || controller_.state() == PathfindState::Paused) {
            controller_.stop(context);
            request_.reset();
        }
        clearHud(context);
    }

    void onSettingsChanged(ModuleContext &context) override {
        if (configuring_) return;
        const auto goals = goalSettings();
        const auto options = navigationSettings();
        if (goals == goalSettings_ && options == navigationSettings_) return;
        const bool paused = controller_.state() == PathfindState::Paused;
        if (goals != goalSettings_ || !request_) {
            startConfigured(context);
        } else {
            start(context, *request_, false);
        }
        if (paused && controller_.active()) controller_.pause(context, tr(context, "Paused after settings update"));
    }

    void onTick(ModuleContext &context) override {
        if (disableAfterTick_) {
            disableAfterTick_ = false;
            if (context.moduleHost()) context.moduleHost()->setEnabled(*this, false);
            return;
        }
        if (controller_.active()) {
            const auto conflict = movementConflict(context);
            if (!conflict.empty()) controller_.pause(context, trf(context, "Disable {0} before resuming {1}", {conflict, "Pathfind"}));
        }
        controller_.tick(context);
        lookAtBreak(context);
        highlight(context, controller_.breakTarget(context));
        const auto state = controller_.state();
        if (state != lastState_) {
            lastState_ = state;
            context.logger().debug("pathfind", controller_.status() + ": " + controller_.detail());
            if (state == PathfindState::Paused || state == PathfindState::Arrived || state == PathfindState::Failed) {
                context.message((state == PathfindState::Failed ? chat::failure : chat::info)("Pathfind " + controller_.status() + ": " + controller_.detail()));
            }
        }
        if (kStatusHud && Clock::now() >= nextHud_) {
            TextPacket packet;
            packet.mType = TextPacket::Type::JukeboxPopup;
            packet.mNeedsTranslation = false;
            packet.mMessage = chat::accent() + "Pathfind " + controller_.status();
            context.sendToPlayer(packet);
            hudShown_ = true;
            nextHud_ = Clock::now() + std::chrono::seconds(1);
        }
        if ((state == PathfindState::Arrived || state == PathfindState::Failed) && context.moduleHost()) {
            context.moduleHost()->setEnabled(*this, false);
        }
    }

    bool onForm(ModuleContext &context) override {
        MenuForm menu("Pathfind");
        menu.body(chat::accent() + controller_.status() + "\n" + chat::gray() + controller_.detail() + "\n\n" + chat::white() +
                  (request_ ? trf(context, "Current task: {0}", {pathfindModeName(request_->mode)}) + "\n" : "") +
                  trf(context, "Configured mode: {0}", {mode_.value()}));
        menu.button(tr(context, "Start configured task"))
            .button(tr(context, "Pause"))
            .button(tr(context, "Resume"))
            .button(tr(context, "Stop"))
            .button(tr(context, "Settings"));
        context.showMenu(menu, [this, &context](size_t button) {
            if (button == 0) startConfigured(context, true);
            else if (button == 1) controller_.pause(context);
            else if (button == 2) resume(context);
            else if (button == 3) stop(context);
            else if (button == 4 && context.moduleHost()) {
                showModuleForm(context, *context.moduleHost(), *this, context.moduleHost()->config().commandPrefix());
            }
        });
        return true;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.empty()) return false;
        std::string action = arguments.front();
        std::transform(action.begin(), action.end(), action.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        static const std::array<const char *, 12> commands = {"goto", "waypoint", "follow", "mine", "chop", "explore",
                                                            "patrol", "pause", "resume", "stop", "status", "help"};
        if (std::find(commands.begin(), commands.end(), action) == commands.end()) return false;
        if (action == "help") {
            context.message(chat::info("Pathfind: goto X Y Z | waypoint NAME | follow PLAYER/nearest | mine X Y Z/BLOCK | "
                                       "chop | explore X Y Z/DIRECTION | patrol NAME,NAME | pause | resume | stop | status"));
            return true;
        }
        std::string error;
        const auto command = parsePathfindCommand(arguments, error);
        if (!command) { context.message(chat::failure(error)); return true; }
        switch (command->kind) {
        case PathfindCommandKind::Start: start(context, command->request, true); break;
        case PathfindCommandKind::Pause: controller_.pause(context); context.message(chat::info(controller_.detail())); break;
        case PathfindCommandKind::Resume: resume(context); break;
        case PathfindCommandKind::Stop: stop(context); break;
        case PathfindCommandKind::Status: context.message(chat::info("Pathfind " + controller_.status() + ": " + controller_.detail())); break;
        }
        return true;
    }

private:
    void lookAtBreak(ModuleContext &context) {
        const auto block = controller_.breakTarget(context);
        const bool breaking =
            block && (controller_.state() == PathfindState::Mining || context.interactor().busy());
        auto &camera = context.automation().camera;
        if (breaking) {
            lookTarget_ = Vector3f{block->x + 0.5f, block->y + 0.5f, block->z + 0.5f};
            idleTicks_ = 0;
        } else if (camera.ownedBy(CameraOwner::Pathfind)) {
            if (++idleTicks_ > kCameraHoldTicks || !controller_.active()) {
                releaseCamera(context);
                return;
            }
            if (block) lookTarget_ = Vector3f{block->x + 0.5f, block->y + 0.5f, block->z + 0.5f};
        } else {
            return;
        }
        if (!camera.ownedBy(CameraOwner::Pathfind)) {
            if (!camera.acquire(context, CameraOwner::Pathfind)) return;
            context.automation().hud.set(HudSection::Overlay, "@ohc");
            swingTicks_ = 0;
        }
        camera.lookAt(context, CameraOwner::Pathfind, context.world().player().position, *lookTarget_, kBreakLook);
        if (breaking && swingTicks_-- <= 0) {
            swingTicks_ = kSwingTicks;
            setHand(context, kHandMarkVariant, ++swing_);
        }
    }

    void releaseCamera(ModuleContext &context) {
        auto &camera = context.automation().camera;
        if (!camera.ownedBy(CameraOwner::Pathfind)) return;
        camera.release(context, CameraOwner::Pathfind);
        context.automation().hud.hide(HudSection::Overlay);
        lookTarget_.reset();
        idleTicks_ = 0;
        setHand(context, 0, swing_);
    }

    static void setHand(ModuleContext &context, int32_t mark, int32_t swing) {
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(context.world().player().runtimeId);
        EntityDataEntry markEntry;
        markEntry.mId = kEntityMarkVariantKey;
        markEntry.mFormat = EntityDataFormat::Int;
        markEntry.mIntValue = mark;
        EntityDataEntry swingEntry;
        swingEntry.mId = kEntityVariantKey;
        swingEntry.mFormat = EntityDataFormat::Int;
        swingEntry.mIntValue = swing;
        data.mMetadata.mEntries = {markEntry, swingEntry};
        context.sendToPlayer(data);
    }

    void highlight(ModuleContext &context, const std::optional<BlockPos> &block) {
        if (block == highlighted_) return;
        if (highlighted_) {
            RemoveActorPacket remove;
            remove.mUniqueActorId = static_cast<int64_t>(highlightId_);
            context.sendToPlayer(remove);
        }
        highlighted_ = block;
        if (!block) return;
        highlightId_ = kHighlightIdBase | ++highlightSerial_;
        AddActorPacket actor;
        actor.mUniqueActorId = static_cast<int64_t>(highlightId_);
        actor.mRuntimeActorId = static_cast<int64_t>(highlightId_);
        actor.mIdentifier = kHighlightIdentifier;
        actor.mPosition = {block->x + 0.5f, static_cast<float>(block->y), block->z + 0.5f};
        EntityDataEntry flags;
        flags.mId = kEntityFlagsKey;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = kNoAiFlag | kSilentFlag;
        EntityDataEntry width;
        width.mId = kEntityWidthKey;
        width.mFormat = EntityDataFormat::Float;
        EntityDataEntry height = width;
        height.mId = kEntityHeightKey;
        actor.mMetadata.mEntries = {flags, width, height};
        context.sendToPlayer(actor);
    }

    std::optional<BlockPos> highlighted_;
    uint64_t highlightId_ = 0;
    uint64_t highlightSerial_ = 0;
    std::optional<Vector3f> lookTarget_;
    int idleTicks_ = 0;
    int swingTicks_ = 0;
    int32_t swing_ = 0;

    PathfindControllerOptions options() const {
        PathfindControllerOptions value;
        value.path.allowBreaking = breaking_.value();
        value.path.allowPlacement = placement_.value();
        value.path.allowSprint = sprint_.value();
        value.path.allowJump = true;
        value.path.allowSwimming = true;
        value.path.allowClimbing = true;
        value.path.maximumDrop = kMaximumDrop;
        value.path.maximumWaterDrop = static_cast<int>(kMaximumDrop);
        value.path.maximumNodes = kMaximumNodes;
        value.path.protectedBlocks = blockList(kProtectedBlocks);
        value.path.placementBlocks = blockList(kPlacementBlocks);
        value.followDistance = kFollowDistance;
        value.maximumDistance = kMaximumDistance;
        value.repathInterval = kRepathInterval;
        value.stuckTimeout = kStuckTimeout;
        value.pauseOnManualInput = true;
        value.patrolLoop = true;
        return value;
    }

    std::string goalSettings() const {
        return mode_.valueJson() + target_.valueJson();
    }

    std::string navigationSettings() const {
        std::string result;
        for (const auto &setting : settings()) {
            result += setting->valueJson();
        }
        return result;
    }

    std::optional<PathfindRequest> configuredRequest(std::string &error) const {
        const auto target = trimmed(target_.value());
        auto tokens = CommandDispatcher::tokenize(target);
        const bool coordinates = tokens.size() == 3;
        std::vector<std::string> arguments;
        if (mode_.is("Chop")) arguments = {"chop"};
        else if (mode_.is("Follow")) arguments = {"follow", target.empty() ? "nearest" : target};
        else if (mode_.is("Patrol")) arguments = {"patrol", target};
        else if (mode_.is("Mine")) arguments = coordinates ? tokens : std::vector<std::string>{target};
        else if (mode_.is("Explore")) arguments = coordinates ? tokens : std::vector<std::string>{target};
        else arguments = coordinates ? tokens : std::vector<std::string>{target};
        if (mode_.is("Mine") || mode_.is("Explore")) {
            arguments.insert(arguments.begin(), mode_.is("Mine") ? "mine" : "explore");
        } else if (mode_.is("GoTo")) {
            arguments.insert(arguments.begin(), coordinates ? "goto" : "waypoint");
        }
        if (target.empty() && !mode_.is("Chop") && !mode_.is("Follow")) {
            error = "Fill Target first (see the module description).";
            return std::nullopt;
        }
        const auto command = parsePathfindCommand(arguments, error);
        return command ? std::optional<PathfindRequest>(command->request) : std::nullopt;
    }

    static std::string movementConflict(ModuleContext &context) {
        return pathfindMovementConflict(context);
    }

    bool start(ModuleContext &context, const PathfindRequest &request, bool activate) {
        try {
            const auto conflict = movementConflict(context);
            if (!conflict.empty()) { context.message(chat::failure(trf(context, "Disable {0} before starting {1}.", {conflict, "Pathfind"}))); return false; }
            const auto configuration = options();
            std::string error;
            if (!controller_.start(context, request, configuration, error)) {
                context.message(chat::failure(error));
                return false;
            }
            request_ = request;
            disableAfterTick_ = false;
            goalSettings_ = goalSettings();
            navigationSettings_ = navigationSettings();
            nextHud_ = Clock::now();
            if (activate && context.moduleHost()) {
                configuring_ = true;
                context.moduleHost()->setEnabled(*this, true);
                configuring_ = false;
            }
            context.message(chat::info("Pathfind " + pathfindModeName(request.mode) + ": " + controller_.status()));
            return true;
        } catch (const std::exception &error) {
            configuring_ = false;
            context.message(chat::failure(error.what()));
            return false;
        }
    }

    bool startConfigured(ModuleContext &context, bool activate = false) {
        std::string error;
        const auto request = configuredRequest(error);
        if (request) return start(context, *request, activate);
        context.message(chat::failure(error));
        return false;
    }

    void resume(ModuleContext &context) {
        const auto conflict = movementConflict(context);
        if (!conflict.empty()) { context.message(chat::failure(trf(context, "Disable {0} before resuming {1}.", {conflict, "Pathfind"}))); return; }
        std::string error;
        if (!controller_.resume(context, error)) { context.message(chat::failure(error)); return; }
        configuring_ = true;
        if (context.moduleHost()) context.moduleHost()->setEnabled(*this, true);
        configuring_ = false;
        context.message(chat::info(trf(context, "{0} resumed.", {"Pathfind"})));
    }

    void stop(ModuleContext &context) {
        controller_.stop(context);
        request_.reset();
        disableAfterTick_ = true;
        clearHud(context);
        context.message(chat::info(trf(context, "{0} stopped.", {"Pathfind"})));
    }

    void resetWorld(ModuleContext &context) {
        controller_.onWorldReset(context);
        request_.reset();
        clearHud(context);
        disableAfterTick_ = true;
    }

    void clearHud(ModuleContext &context) {
        if (!hudShown_) return;
        TextPacket packet;
        packet.mType = TextPacket::Type::JukeboxPopup;
        packet.mNeedsTranslation = false;
        packet.mMessage = " ";
        context.sendToPlayer(packet);
        hudShown_ = false;
    }

    ChoiceSetting &mode_;
    TextSetting &target_;
    ToggleSetting &sprint_, &breaking_, &placement_;
    PathfindController controller_;
    std::optional<PathfindRequest> request_;
    std::string goalSettings_, navigationSettings_;
    PathfindState lastState_ = PathfindState::Idle;
    Clock::time_point nextHud_{};
    bool configuring_ = false;
    bool hudShown_ = false;
    bool disableAfterTick_ = false;
};

SOLAR_MODULE(Pathfind);

}
}
