#include "Fixture.h"
#include "solar/game/pathfinding/PathfindController.h"

#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <thread>

namespace {
using pathfind_test::Context;
using pathfind_test::near;
using pathfind_test::require;

solar::PathfindRequest goTo(double x = 4.5, double y = 65, double z = 4.5) {
    solar::PathfindRequest request;
    request.hasCoordinates = true;
    request.destination = {x, y, z};
    return request;
}

void requireDestination(const solar::PathfindController &controller, const solar::Position &expected) {
    const auto destination = controller.destination();
    require(destination && near(destination->x, expected.x) && near(destination->y, expected.y) &&
            near(destination->z, expected.z), "Unexpected feet destination: state=" + controller.status() +
            " expected=" + std::to_string(expected.x) + "," + std::to_string(expected.y) + "," +
            std::to_string(expected.z) + " actual=" + (destination ? std::to_string(destination->x) + "," +
            std::to_string(destination->y) + "," + std::to_string(destination->z) : "none"));
}

void permissionsAndInvalidRequests() {
    Context context;
    context.flatChunk();
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    std::string error;
    require(controller.start(context, goTo(), options, error), error);
    const auto original = *controller.destination();
    auto mine = goTo(1, 64, 1);
    mine.mode = solar::PathfindMode::Mine;
    mine.block = {1, 64, 1};
    options.path.allowBreaking = false;
    require(!controller.start(context, mine, options, error) && !error.empty(),
            "Mine must reject when block breaking is disabled");
    requireDestination(controller, original);
    require(controller.active() && context.teleporter().pathActive(),
            "Rejected Mine must preserve the prior navigation task");
    for (double invalid : {std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN(), 30000001.0}) {
        require(!controller.start(context, goTo(invalid), options, error) && !error.empty(),
                "Invalid coordinate request must fail even without command parser");
        requireDestination(controller, original);
    }
    options.maximumDistance = 2;
    require(!controller.start(context, goTo(100), options, error), "Maximum distance must bound navigation");
    requireDestination(controller, original);
    context.interactor().useItem();
    options.maximumDistance = 256;
    require(!controller.start(context, goTo(6.5), options, error),
            "Unrelated block interaction must reject replacement navigation");
    requireDestination(controller, original);
    require(context.teleporter().pathActive(), "Rejected replacement must preserve existing movement");
    context.interactor().cancel();
    controller.stop(context);

    mine.hasCoordinates = false;
    mine.target = "stone";
    options.maximumDistance = 256;
    options.path.allowBreaking = true;
    options.path.protectedBlocks = {"minecraft:stone"};
    require(!controller.start(context, mine, options, error), "Mine must reject a protected block identifier");
    mine.hasCoordinates = true;
    require(!controller.start(context, mine, options, error), "Mine must reject a loaded protected block position");
}

void waypointsAndDimensions() {
    Context context;
    context.flatChunk();
    const auto server = context.serverAddress();
    context.waypoints().add({"Home Base", "other.example:19132", 0, {100, 80, 100}});
    context.waypoints().add({"Home Base", server, 1, {200, 90, 200}});
    context.waypoints().add({"Home Base", server, 0, {4.5, 65 + solar::kPlayerEyeHeight, 4.5}});
    solar::PathfindRequest request;
    request.target = "home base";
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    std::string error;
    require(controller.start(context, request, options, error), error);
    requireDestination(controller, {4.5, 65, 4.5});
    controller.stop(context);
    context.waypoints().add({"Nether Only", server, 1, {2, 70, 2}});
    request.target = "Nether Only";
    require(!controller.start(context, request, options, error) && !error.empty(),
            "Waypoint in another dimension must not resolve");
    require(!controller.active(), "Rejected waypoint must leave idle controller idle");
    request.target = "Home Base";
    require(controller.start(context, request, options, error), error);
    context.dimension(1);
    controller.tick(context);
    require(!controller.active() && !context.teleporter().pathActive(),
            "Dimension change must stop the old navigation task");
}

void pauseResumeStop() {
    Context context;
    context.flatChunk();
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    std::string error;
    require(!controller.resume(context, error), "Idle controller cannot resume");
    require(controller.start(context, goTo(), options, error), error);
    controller.pause(context, "Testing pause");
    require(controller.state() == solar::PathfindState::Paused && !context.teleporter().pathActive(),
            "Pause must suspend the movement engine");
    requireDestination(controller, goTo().destination);
    controller.tick(context);
    require(controller.state() == solar::PathfindState::Paused, "Tick must not resume a paused task");
    require(controller.resume(context, error), error);
    require(controller.active() && context.teleporter().pathActive(), "Resume must restart the retained task");
    controller.stop(context);
    require(!controller.active() && !context.teleporter().pathActive(), "Stop must cancel navigation");
    const auto packets = context.serverPackets.size();
    for (int i = 0; i < 10; ++i) {
        context.teleporter().update();
        controller.tick(context);
    }
    require(!controller.active() && !context.teleporter().pathActive(), "Stopped task must remain stopped");
    require(context.serverPackets.size() == packets, "Stopped navigation must not send new movement");
    require(!controller.resume(context, error), "Stopped task cannot resume");
}

void cancellationIsNotArrival() {
    Context context;
    context.flatChunk();
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    std::string error;
    require(controller.start(context, goTo(), options, error), error);
    context.teleporter().stopPath();
    controller.tick(context);
    require(controller.state() != solar::PathfindState::Arrived,
            "Externally cancelled engine must not report destination arrival");
    require(!controller.active(), "Cancelled engine must terminate the controller task");
}

void manualPauseAndExploreArrival() {
    Context context;
    context.flatChunk();
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    std::string error;
    require(controller.start(context, goTo(), options, error), error);
    const auto input = context.input(true);
    controller.onInput(context, input);
    require(controller.state() == solar::PathfindState::Paused,
            "Manual movement must pause when pause-on-manual-input is enabled");
    require(controller.resume(context, error), error);
    controller.stop(context);

    options.pauseOnManualInput = false;
    require(controller.start(context, goTo(), options, error), error);
    const auto continuing = context.input(true);
    controller.onInput(context, continuing);
    require(controller.state() != solar::PathfindState::Paused,
            "Manual movement must not pause when pause-on-manual-input is disabled");
    controller.stop(context);

    auto explore = goTo(0.5, 65.7, 0.5);
    explore.mode = solar::PathfindMode::Explore;
    controller.start(context, explore, options, error);
    require(controller.state() != solar::PathfindState::Arrived,
            "Explore must not declare arrival at the wrong height");
    controller.stop(context);
    explore.destination = {1.2, 65, 0.5};
    controller.start(context, explore, options, error);
    require(controller.state() != solar::PathfindState::Arrived,
            "Explore must not declare arrival outside the configured arrival tolerance");
    controller.stop(context);
}

void patrolOrderAndStop() {
    Context context;
    context.flatChunk();
    const auto server = context.serverAddress();
    context.waypoints().add({"First", server, 0, {0.5, 65 + solar::kPlayerEyeHeight, 0.5}});
    context.waypoints().add({"Second", server, 0, {5.5, 65 + solar::kPlayerEyeHeight, 5.5}});
    solar::PathfindRequest request;
    request.mode = solar::PathfindMode::Patrol;
    request.waypoints = {"First", "Second", "First"};
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    options.repathInterval = std::chrono::milliseconds{1};
    std::string error;
    require(controller.start(context, request, options, error), error);
    requireDestination(controller, {0.5, 65, 0.5});
    for (int i = 0; i < 20 && near(controller.destination()->x, 0.5); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
        context.input();
        context.teleporter().update();
        controller.tick(context);
    }
    requireDestination(controller, {5.5, 65, 5.5});
    controller.pause(context);
    require(controller.resume(context, error), error);
    requireDestination(controller, {5.5, 65, 5.5});
    controller.stop(context);
    for (int i = 0; i < 10; ++i) {
        context.teleporter().update();
        controller.tick(context);
    }
    require(!controller.active() && !context.teleporter().pathActive(),
            "Stopped patrol must not take another waypoint task");

    request.waypoints = {"First", "Missing"};
    require(!controller.start(context, request, options, error),
            "All patrol waypoints must validate before starting");
    require(!context.teleporter().pathActive(), "Invalid patrol must not start its first leg");
}

void interactionOwnership() {
    Context context;
    std::optional<solar::InteractionResult> mineResult;
    std::optional<solar::InteractionResult> unrelatedResult;
    const auto task = context.interactor().breakBlockOwned({1, 64, 1},
        [&](solar::InteractionResult result) { mineResult = result; });
    context.interactor().useItem([&](solar::InteractionResult result) { unrelatedResult = result; });
    require(task != 0 && context.interactor().cancelOwned(task), "Owned interaction must cancel by its task id");
    require(mineResult == solar::InteractionResult::Cancelled, "Owned callback must acknowledge cancellation");
    require(context.interactor().busy() && !unrelatedResult,
            "Cancelling owned mining must preserve unrelated queued interactions");
    require(!context.interactor().cancelOwned(task) && !context.interactor().cancelOwned(0),
            "Repeated or empty owner cancellation must have no effect");
    context.interactor().cancel();
    require(unrelatedResult == solar::InteractionResult::Cancelled && !context.interactor().busy(),
            "Unrelated interaction must remain independently cancellable");

    unrelatedResult.reset();
    mineResult.reset();
    context.interactor().useItem([&](solar::InteractionResult result) { unrelatedResult = result; });
    const auto queued = context.interactor().breakBlockOwned({1, 64, 1},
        [&](solar::InteractionResult result) { mineResult = result; });
    require(context.interactor().cancelOwned(queued), "Owned queued task must cancel behind unrelated task");
    require(context.interactor().busy() && !unrelatedResult && mineResult == solar::InteractionResult::Cancelled,
            "Cancelling a queued owned task must preserve the current unrelated task");
    context.interactor().cancel();
}

solar::PathfindRequest mineTarget() {
    auto request = goTo(1, 65, 0);
    request.mode = solar::PathfindMode::Mine;
    request.block = {1, 65, 0};
    return request;
}

void beginMine(Context &context, solar::PathfindController &controller) {
    context.flatChunk();
    context.block({1, 65, 0}, "minecraft:stone");
    solar::PathfindControllerOptions options;
    options.path.allowBreaking = true;
    std::string error;
    require(controller.start(context, mineTarget(), options, error), error);
    for (int i = 0; i < 50 && controller.state() != solar::PathfindState::Mining; ++i) {
        context.input();
        controller.tick(context);
    }
    require(controller.state() == solar::PathfindState::Mining && context.interactor().busy(),
            "Reachable Mine must navigate and enqueue a real owned mining interaction");
    bool destroySent = false;
    for (int i = 0; i < 20 && !destroySent; ++i) {
        const auto input = context.input();
        destroySent = input.mHasItemUseTransaction &&
                      input.mItemUseTransaction.mActionType == static_cast<int32_t>(solar::BlockUseKind::Destroy);
        controller.tick(context);
    }
    require(destroySent && controller.state() == solar::PathfindState::Mining,
            "Mine must send destroy intent and remain Mining until server acknowledgement");
}

void miningAcknowledgement() {
    {
        Context context(true);
        solar::PathfindController controller;
        beginMine(context, controller);
        context.block({1, 65, 0}, "minecraft:air");
        context.input();
        controller.tick(context);
        require(controller.state() == solar::PathfindState::Arrived && !context.interactor().busy(),
                "Server block removal must acknowledge mining and finish the task");
    }
    {
        Context context(true);
        solar::PathfindController controller;
        beginMine(context, controller);
        for (int i = 0; i < 65 && controller.active(); ++i) {
            context.input();
            controller.tick(context);
        }
        require(controller.state() == solar::PathfindState::Failed && !context.interactor().busy(),
                "Unacknowledged mining must fail after the interactor confirmation limit");
    }
    {
        Context context(true);
        solar::PathfindController controller;
        beginMine(context, controller);
        controller.stop(context);
        require(!context.interactor().busy(), "Stopping Mine must cancel the owned interaction");
        solar::PathfindControllerOptions options;
        std::string error;
        require(controller.start(context, goTo(4.5), options, error), error);
        context.block({1, 65, 0}, "minecraft:air");
        controller.tick(context);
        requireDestination(controller, goTo(4.5).destination);
        require(controller.state() != solar::PathfindState::Arrived && controller.active(),
                "Late mining acknowledgement must not complete a new navigation task");
        controller.stop(context);
    }
}

void loadedFrontierIsNotFinalArrival() {
    Context context;
    context.flatChunk();
    context.position({2.5, 65, 2.5});
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    std::string error;
    const auto request = goTo(40.5, 65, 2.5);
    require(controller.start(context, request, options, error), error);
    require(context.teleporter().pathActive(), "Distant GoTo must advance through loaded terrain toward the frontier");
    requireDestination(controller, request.destination);
    for (int i = 0; i < 2000 && controller.state() != solar::PathfindState::Waiting && controller.active(); ++i) {
        context.input();
        controller.tick(context);
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    require(controller.state() == solar::PathfindState::Waiting,
            "Partial route arrival must wait for terrain; controller=" + controller.status() +
            " detail=" + controller.detail() + " engine=" + context.teleporter().pathDetail() +
            " feetX=" + std::to_string(context.world().player().feetPosition().x) +
            " feetY=" + std::to_string(context.world().player().feetPosition().y) +
            " feetZ=" + std::to_string(context.world().player().feetPosition().z));
    requireDestination(controller, request.destination);
    require(context.world().player().feetPosition().x > 3 && !context.teleporter().pathActive(),
            "Frontier wait must follow actual movement through the loaded chunk");
    controller.stop(context);
}

void deepMiningThroughSolidTerrain() {
    for (const int variant : {0, 1, 2, 3}) {
        const bool coordinates = variant != 0;
        const bool creative = variant != 3;
        Context context(creative);
        context.solidChunk();
        context.position({8.5, 65, 8.5});
        if (!creative) {
            ItemStack pickaxe;
            pickaxe.mDefinition = std::make_shared<ItemDefinition>("minecraft:diamond_pickaxe", 1, false, Tag::ofCompound());
            pickaxe.mCount = 1;
            pickaxe.mTag = Tag::ofCompound();
            auto efficiency = Tag::ofCompound();
            efficiency.putShort("id", 15);
            efficiency.putShort("lvl", 5);
            pickaxe.mTag.put("ench", Tag::ofList(Tag::Type::Compound, {efficiency}));
            context.inventory().assume({solar::ContainerKind::Inventory, 4}, pickaxe);
        }
        const std::string targetName = variant == 2 ? "minecraft:stone" : "minecraft:diamond_ore";
        context.block({8, 7, 8}, targetName);
        solar::PathfindRequest request;
        request.mode = solar::PathfindMode::Mine;
        request.hasCoordinates = coordinates;
        request.block = {8, 7, 8};
        request.target = coordinates ? "" : "minecraft:diamond_ore";
        solar::PathfindControllerOptions options;
        options.path.allowBreaking = true;
        options.path.allowPlacement = false;
        options.path.maximumChanges = 32;
        options.stuckTimeout = std::chrono::seconds{30};
        solar::PathfindController controller;
        std::string error;
        require(controller.start(context, request, options, error), error);
        require(context.teleporter().pathActive(), "Encased ore must produce a route toward a carved standing position");
        const auto started = std::chrono::steady_clock::now();
        double lowest = 65;
        size_t tunnelBlocks = 0;
        bool minedOre = false;
        std::optional<std::chrono::milliseconds> firstAction;
        for (int tick = 0; tick < 16000 && controller.active() &&
                           std::chrono::steady_clock::now() - started < std::chrono::seconds{30}; ++tick) {
            const auto input = context.input();
            if (input.mHasItemUseTransaction &&
                input.mItemUseTransaction.mActionType == static_cast<int32_t>(solar::BlockUseKind::Destroy)) {
                if (!firstAction) firstAction = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started);
                const auto &block = input.mItemUseTransaction.mBlockPosition;
                if (block.x == 8 && block.y == 7 && block.z == 8) {
                    require(controller.state() == solar::PathfindState::Mining,
                            "Reserved ore must only be mined by the final owned mining interaction");
                    minedOre = true;
                } else {
                    ++tunnelBlocks;
                }
                context.block({block.x, block.y, block.z}, "minecraft:air");
            }
            controller.tick(context);
            lowest = std::min(lowest, static_cast<double>(context.world().player().feetPosition().y));
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        require(controller.state() == solar::PathfindState::Arrived && minedOre && lowest <= 10 && tunnelBlocks >= 50,
                "Deep Mine must descend from Y65 to oreY7 and finish only after acknowledgement: state=" +
                controller.status() + " detail=" + controller.detail() + " lowest=" + std::to_string(lowest) +
                " tunnel-blocks=" + std::to_string(tunnelBlocks));
        require(firstAction && firstAction->count() < 500,
                "Deep mining must begin useful digging without waiting for the full descent plan");
        std::cout << "Deep Mine " << (coordinates ? "coordinates " : "identifier ") << targetName
                  << (creative ? " creative" : " survival")
                  << ": first break=" << firstAction->count() << "ms, tunnel blocks=" << tunnelBlocks
                  << ", lowestY=" << lowest << '\n';
    }
}

void followingTracksPlayersAndWaits() {
    Context context;
    context.flatChunk();
    auto addPlayer = [&](const std::string &name, int64_t id, const solar::Position &feet) {
        AddPlayerPacket packet;
        packet.mUsername = name;
        packet.mRuntimeActorId = id;
        packet.mAbilities.mUniqueActorId = id;
        packet.mPosition = {static_cast<float>(feet.x), static_cast<float>(feet.y + solar::kPlayerEyeHeight),
                            static_cast<float>(feet.z)};
        packet.mMotion = {};
        packet.mRotation = {};
        context.worldPacket(packet);
    };
    addPlayer("Alice Smith", 2, {8.5, 65, 8.5});
    solar::PathfindRequest request;
    request.mode = solar::PathfindMode::Follow;
    request.target = "alice smith";
    solar::PathfindController controller;
    solar::PathfindControllerOptions options;
    options.repathInterval = std::chrono::milliseconds{1};
    options.stuckTimeout = std::chrono::seconds{1};
    std::string error;
    require(controller.start(context, request, options, error) && context.teleporter().pathActive(), error);
    requireDestination(controller, {8.5, 65, 8.5});
    const auto generation = context.teleporter().pathGeneration();
    MoveActorAbsolutePacket movement;
    movement.mRuntimeActorId = 2;
    movement.mPosition = {10.5f, 65 + solar::kPlayerEyeHeight, 8.5f};
    movement.mRotation = {};
    movement.mOnGround = true;
    context.worldPacket(movement);
    std::this_thread::sleep_for(std::chrono::milliseconds{2});
    controller.tick(context);
    requireDestination(controller, {10.5, 65, 8.5});
    require(context.teleporter().pathGeneration() > generation, "Follow must replan when its player moves");
    controller.stop(context);

    addPlayer("Bob", 3, {0.8, 65, 0.5});
    request.target = "nearest";
    require(controller.start(context, request, options, error), error);
    requireDestination(controller, {0.8, 65, 0.5});
    require(controller.state() == solar::PathfindState::Waiting && !context.teleporter().pathActive(),
            "Nearest follow must stop moving within follow distance");
    UpdateAttributesPacket health;
    health.mRuntimeActorId = 3;
    AttributeData attribute;
    attribute.mName = "minecraft:health";
    attribute.mValue = 0;
    attribute.mMaximum = 20;
    health.mAttributes.push_back(attribute);
    context.worldPacket(health);
    std::this_thread::sleep_for(std::chrono::milliseconds{2});
    controller.tick(context);
    requireDestination(controller, {10.5, 65, 8.5});
    require(context.teleporter().pathActive(), "Nearest Follow must replace a cached dead target with a living player");
    controller.stop(context);
    health.mAttributes.front().mValue = 20;
    context.worldPacket(health);
    request.target = "Bob";
    require(controller.start(context, request, options, error), error);
    std::this_thread::sleep_for(std::chrono::milliseconds{1100});
    controller.tick(context);
    require(controller.state() == solar::PathfindState::Waiting,
            "A present player within follow distance must remain healthy waiting beyond stuck timeout");
    RemoveActorPacket removed;
    removed.mUniqueActorId = 3;
    context.worldPacket(removed);
    std::this_thread::sleep_for(std::chrono::milliseconds{1100});
    controller.tick(context);
    require(controller.state() == solar::PathfindState::Failed,
            "Follow must fail after its named player is missing beyond the waiting timeout");
}
}

int main() {
    try {
        permissionsAndInvalidRequests();
        waypointsAndDimensions();
        pauseResumeStop();
        cancellationIsNotArrival();
        manualPauseAndExploreArrival();
        patrolOrderAndStop();
        interactionOwnership();
        miningAcknowledgement();
        loadedFrontierIsNotFinalArrival();
        deepMiningThroughSolidTerrain();
        followingTracksPlayersAndWaits();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
