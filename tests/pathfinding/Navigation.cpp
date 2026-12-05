#include "Fixture.h"
#include "solar/game/pathfinding/Pathfinder.h"
#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/pathfinding/CoarseRoute.h"

#include "Protocol/Packets/CorrectPlayerMovePredictionPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <thread>

namespace {
using pathfind_test::Context;
using pathfind_test::require;

solar::PathQuery query(const solar::MotionVector &start, const solar::MotionVector &destination) {
    solar::PathQuery value;
    value.start.correct(start, {}, true);
    value.destination = destination;
    value.options.allowBreaking = false;
    value.options.allowJump = false;
    value.options.allowSprint = false;
    value.options.maximumNodes = 1500;
    value.options.margin = 2;
    value.options.searchBudget = std::chrono::milliseconds{5};
    return value;
}

solar::PathStatus search(solar::Pathfinder &finder, const solar::PathQuery &value) {
    finder.begin(value);
    for (int i = 0; i < 1000 && finder.status() == solar::PathStatus::Searching; ++i) finder.advance();
    require(finder.status() != solar::PathStatus::Searching, "Fixture search did not terminate within budget");
    return finder.status();
}

void jumpPolicy() {
    Context context;
    context.flatChunk();
    solar::NavigationWorld world(context.blocks());
    solar::Pathfinder finder(world, {});
    const auto value = query({1.5f, 65, 1.5f}, {3.5f, 65, 1.5f});
    require(search(finder, value) == solar::PathStatus::Found, "Flat walk route should be reachable");
    require(!finder.path().empty(), "Flat route must include movement steps");
    for (const auto &step : finder.path()) {
        require(step.travel != solar::PathTravel::Jump, "No-jump search must not produce jump edges");
        require(!solar::Pathfinder::steer(value.start, step, 0, 0, value.options).jump,
                "No-jump steering must not press jump");
    }
    context.block({3, 65, 1}, "minecraft:stone");
    auto ascent = query({2.5f, 65, 1.5f}, {3.5f, 66, 1.5f});
    require(search(finder, ascent) != solar::PathStatus::Found,
            "A one-block ascent must not succeed with jumping disabled");
    ascent.options.allowJump = true;
    require(search(finder, ascent) == solar::PathStatus::Found, "One-block ascent should succeed with jumping enabled");
    require(std::any_of(finder.path().begin(), finder.path().end(), [](const solar::PathStep &step) {
        return step.travel == solar::PathTravel::Jump;
    }), "Ascent route must contain a jump edge");
}

void arrivalConditions() {
    Context context;
    context.flatChunk();
    solar::NavigationWorld world(context.blocks());
    solar::MovementSimulator motion;
    solar::PathStep goal;
    goal.destination = {2.5f, 65, 2.5f};
    goal.stop = true;
    solar::PathOptions options;
    motion.correct(goal.destination, {}, true);
    require(solar::Pathfinder::arrived(motion, goal, world, options), "Stopped grounded player at goal must arrive");
    motion.correct(goal.destination, {0.2f, 0, 0}, true);
    require(!solar::Pathfinder::arrived(motion, goal, world, options), "Moving through a stop goal must not arrive");
    motion.correct(goal.destination, {}, false);
    require(!solar::Pathfinder::arrived(motion, goal, world, options), "Airborne player must not falsely arrive");
    motion.correct({2.5f, 66, 2.5f}, {}, true);
    require(!solar::Pathfinder::arrived(motion, goal, world, options), "Wrong-height position must not arrive");
    motion.correct({3.5f, 65, 2.5f}, {}, true);
    require(!solar::Pathfinder::arrived(motion, goal, world, options), "Nearby cell must not falsely arrive");
}

void placementPolicy() {
    Context context;
    context.flatChunk();
    for (int x : {2, 3})
        for (int z = 0; z < 16; ++z) context.block({x, 64, z}, "minecraft:air");
    solar::NavigationWorld world(context.blocks());
    solar::Pathfinder finder(world, {});
    auto bridge = query({1.5f, 65, 7.5f}, {4.5f, 65, 7.5f});
    bridge.options.maximumDrop = 0;
    bridge.options.allowPlacement = true;
    bridge.options.placementBlocks = {"minecraft:stone"};
    bridge.material = {"minecraft:dirt", 8};
    require(search(finder, bridge) != solar::PathStatus::Found,
            "Bridge search must reject material outside the placement allowlist");
    bridge.options.placementBlocks = {"minecraft:dirt"};
    require(search(finder, bridge) == solar::PathStatus::Found,
            "Permitted placement material must allow bridging a loaded gap");
    bool placed = false;
    for (const auto &step : finder.path()) {
        for (const auto &action : step.actions) {
            if (action.kind != solar::PathActionKind::Place) continue;
            placed = true;
            require(action.item == "minecraft:dirt", "Bridge must use an allowed placement material");
        }
    }
    require(placed, "Bridge route must contain placement actions");
}

void unloadedTerrainAndCancellation() {
    Context context;
    solar::NavigationWorld world(context.blocks());
    solar::Pathfinder finder(world, {});
    require(search(finder, query({1.5f, 65, 1.5f}, {3.5f, 65, 1.5f})) != solar::PathStatus::Found,
            "Unloaded terrain must not be treated as walkable air");
    context.flatChunk();
    finder.begin(query({1.5f, 65, 1.5f}, {9.5f, 65, 9.5f}));
    finder.cancel();
    require(finder.status() == solar::PathStatus::Idle && finder.path().empty(),
            "Cancelling search must clear status and path");
    require(finder.advance() == solar::PathStatus::Idle, "Cancelled search must not advance another task");
}

void protectedBlocks() {
    Context context;
    context.flatChunk();
    for (int y : {65, 66})
        for (int z = 0; z < 16; ++z) context.block({2, y, z}, "minecraft:stone");
    solar::NavigationWorld world(context.blocks());
    solar::Pathfinder finder(world, [](const solar::BlockPos &block, const solar::MotionVector &, bool) {
        solar::PathAction action;
        action.kind = solar::PathActionKind::Break;
        action.block = block;
        action.ticks = 1;
        return std::optional<solar::PathAction>{action};
    });
    auto tunnel = query({1.5f, 65, 7.5f}, {3.5f, 65, 7.5f});
    tunnel.options.allowBreaking = true;
    require(search(finder, tunnel) == solar::PathStatus::Found, "Breakable wall should allow a mining route");
    bool broke = false;
    for (const auto &step : finder.path())
        for (const auto &action : step.actions) broke |= action.kind == solar::PathActionKind::Break;
    require(broke, "Wall route must contain breaking actions");
    tunnel.options.protectedBlocks = {"minecraft:stone"};
    require(search(finder, tunnel) != solar::PathStatus::Found,
            "Protected blocks must remain forbidden even when callback offers a break action");
}

void responsiveRollingNavigation() {
    Context context;
    for (int chunk = 0; chunk < 4; ++chunk) context.flatChunk(chunk, 0);
    context.position({2.5, 65, 7.5});
    solar::PathOptions options;
    options.allowBreaking = false;
    options.allowPlacement = false;
    const auto started = std::chrono::steady_clock::now();
    require(context.teleporter().startPath({60.5, 65 + solar::kPlayerEyeHeight, 7.5}, options),
            "Long rolling navigation must start");
    std::optional<std::chrono::milliseconds> firstMovement;
    bool obstacleAdded = false;
    std::chrono::microseconds longestInput{};
    for (int tick = 0; tick < 6000 && context.teleporter().pathActive() &&
                       std::chrono::steady_clock::now() - started < std::chrono::seconds{8}; ++tick) {
        const auto before = std::chrono::steady_clock::now();
        context.input();
        longestInput = std::max(longestInput, std::chrono::duration_cast<std::chrono::microseconds>(
                                                  std::chrono::steady_clock::now() - before));
        const auto x = context.world().player().feetPosition().x;
        if (!firstMovement && x > 2.6f) {
            firstMovement = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started);
        }
        if (!obstacleAdded && x > 4.0f && x < 6.0f) {
            context.block({7, 65, 7}, "minecraft:stone");
            context.block({7, 66, 7}, "minecraft:stone");
            obstacleAdded = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    require(firstMovement && firstMovement->count() < 500,
            "Rolling navigation must begin moving within500ms without waiting for the entire58-block route");
    require(obstacleAdded && context.teleporter().pathStatus() == solar::PathExecutionStatus::Arrived &&
            context.world().player().feetPosition().x > 60.3f,
            "Rolling route must adapt to an obstacle introduced while moving and reach the real goal: " +
            context.teleporter().pathDetail() + " feet=" + std::to_string(context.world().player().feetPosition().x) +
            "," + std::to_string(context.world().player().feetPosition().y) + "," +
            std::to_string(context.world().player().feetPosition().z));
    require(longestInput < std::chrono::milliseconds{50},
            "Incremental search must not block a game input for a full server tick");
    std::cout << "Rolling navigation: first movement=" << firstMovement->count()
              << "ms, maximum input=" << longestInput.count() << "us\n";
    require(context.teleporter().startPath({2.5, 65 + solar::kPlayerEyeHeight, 7.5}, options),
            "Return navigation must start after arrival");
    for (int tick = 0; tick < 100 && context.world().player().feetPosition().x > 60.2f; ++tick) {
        context.input();
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    require(context.teleporter().pathActive(), "Return route must have active movement before cancellation");
    context.teleporter().stopPath();
    const auto stopped = context.world().player().position;
    for (int tick = 0; tick < 30; ++tick) {
        context.teleporter().update();
        context.input();
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    require(!context.teleporter().pathActive() && context.teleporter().pathStatus() == solar::PathExecutionStatus::Cancelled &&
            pathfind_test::near(context.world().player().position.x, stopped.x) &&
            pathfind_test::near(context.world().player().position.z, stopped.z),
            "Queued continuation must never resume movement after cancellation");
}

void mountainUsesNaturalSlope() {
    for (const bool summit : {true, false}) {
        Context context;
        context.flatChunk();
        context.position({8.5, 65, 4.5});
        for (int x = 5; x <= 11; ++x)
            for (int z = 5; z <= 11; ++z)
                for (int y = 65; y <= 70; ++y) context.block({x, y, z}, "minecraft:obsidian");
        for (int z = 5; z <= 10; ++z)
            for (int y = 65; y <= z + 60; ++y) context.block({4, y, z}, "minecraft:obsidian");
        ItemStack pickaxe;
        pickaxe.mDefinition = std::make_shared<ItemDefinition>("minecraft:iron_pickaxe", 1, false, Tag::ofCompound());
        pickaxe.mCount = 1;
        context.inventory().assume({solar::ContainerKind::Inventory, 0}, pickaxe);
        solar::PathOptions options;
        options.allowBreaking = true;
        options.allowPlacement = false;
        const auto started = std::chrono::steady_clock::now();
        const solar::Position destination = summit ? solar::Position{8.5, 71, 8.5} : solar::Position{4.5, 68, 7.5};
        solar::NavigationWorld terrain(context.blocks());
        solar::CoarseRoute surface(terrain);
        auto surfaceOptions = options;
        surfaceOptions.allowBreaking = false;
        surface.begin({8.5f, 65, 4.5f}, {static_cast<float>(destination.x), static_cast<float>(destination.y),
                                      static_cast<float>(destination.z)}, surfaceOptions, true);
        for (int slice = 0; slice < 1000 && surface.status() == solar::PathStatus::Searching; ++slice) surface.advance();
        require(surface.status() == solar::PathStatus::Found && surface.result().reached &&
                std::any_of(surface.result().waypoints.begin(), surface.result().waypoints.end(),
                            [](const auto &point) { return point.x < 5 && point.y > 65.5f; }),
                "Surface search must retain a complete route through the natural slope despite its initial retreat");
        require(context.teleporter().startPath({destination.x, destination.y + solar::kPlayerEyeHeight, destination.z}, options),
                "Mountain destination must start navigation");
        bool usedSlope = false;
        int destroyedBlocks = 0;
        for (int tick = 0; tick < 8000 && context.teleporter().pathActive() &&
                           std::chrono::steady_clock::now() - started < std::chrono::seconds{12}; ++tick) {
            const auto input = context.input();
            if (input.mHasItemUseTransaction &&
                input.mItemUseTransaction.mActionType == static_cast<int32_t>(solar::BlockUseKind::Destroy)) {
                ++destroyedBlocks;
                const auto &block = input.mItemUseTransaction.mBlockPosition;
                context.block({block.x, block.y, block.z}, "minecraft:air");
            }
            const auto feet = context.world().player().feetPosition();
            if (feet.x < 5.0f && feet.y > 65.5f) usedSlope = true;
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        const auto feet = context.world().player().feetPosition();
        require(destroyedBlocks == 0 && usedSlope &&
                context.teleporter().pathStatus() == solar::PathExecutionStatus::Arrived &&
                pathfind_test::near(feet.y, destination.y),
                "Mountain navigation must turn toward the natural slope instead of mining its expensive face: " +
                context.teleporter().pathDetail() + " breaks=" + std::to_string(destroyedBlocks) +
                " feet=" + std::to_string(feet.x) + "," + std::to_string(feet.y) + "," + std::to_string(feet.z));
        std::cout << "Mountain " << (summit ? "summit" : "middle") << ": reached without breaking; surface cost="
                  << surface.result().cost << " ticks\n";
    }
}

void verticalDiggingPolicies() {
    Context context(true);
    context.solidChunk();
    solar::NavigationWorld world(context.blocks());
    solar::Pathfinder finder(world, [](const solar::BlockPos &block, const solar::MotionVector &, bool) {
        return std::optional<solar::PathAction>{{solar::PathActionKind::Break, block, "minecraft:air", 0, 1, 1}};
    });
    auto descent = query({8.5f, 65, 8.5f}, {8.5f, 63, 8.5f});
    descent.options.maximumDrop = 1;
    require(search(finder, descent) != solar::PathStatus::Found, "Solid terrain descent must require breaking permission");
    descent.options.allowBreaking = true;
    require(search(finder, descent) == solar::PathStatus::Found, "A controlled shaft must allow a two-layer descent");
    for (const auto &step : finder.path()) {
        require(step.destination.y >= 63, "Shaft descent must retain a supported bottom");
        for (const auto &action : step.actions)
            require(action.block.y >= 63, "Shaft must not break the destination's supporting floor");
    }
    descent.options.reservedBlocks = {{8, 64, 8}};
    descent.destination = {9.5f, 63, 8.5f};
    require(search(finder, descent) == solar::PathStatus::Found, "Exact reserved stone must permit a route around it");
    for (const auto &step : finder.path())
        for (const auto &action : step.actions)
            require(!(action.block == solar::BlockPos{8, 64, 8}), "Reserved target must survive all tunnel actions");
    descent.options.protectedBlocks = {"minecraft:stone"};
    require(search(finder, descent) != solar::PathStatus::Found, "Protected stone must prohibit shaft and staircase carving");
    descent.options.protectedBlocks.clear();
    descent.options.reservedBlocks.clear();
    descent.options.maximumDrop = 0;
    require(search(finder, descent) != solar::PathStatus::Found, "Zero permitted fall must prohibit a digging descent");
}

ItemStack miningItem(const std::string &name, int efficiency = 0) {
    ItemStack item;
    item.mDefinition = std::make_shared<ItemDefinition>(name, 1, false, Tag::ofCompound());
    item.mCount = 1;
    item.mTag = Tag::ofCompound();
    if (efficiency > 0) {
        auto enchantment = Tag::ofCompound();
        enchantment.putShort("id", 15);
        enchantment.putShort("lvl", static_cast<int16_t>(efficiency));
        item.mTag.put("ench", Tag::ofList(Tag::Type::Compound, {enchantment}));
    }
    return item;
}

void miningToolSelection() {
    for (const bool creative : {false, true}) {
        Context context(creative);
        context.flatChunk();
        context.block({2, 65, 2}, "minecraft:dirt");
        auto &inventory = context.inventory();
        const auto book = miningItem("minecraft:enchanted_book", 5);
        inventory.assume({solar::ContainerKind::Inventory, 0}, book);
        inventory.assume({solar::ContainerKind::Inventory, 4}, miningItem("minecraft:torch"));
        inventory.select(4);
        solar::NavigationWorld world(context.blocks());
        solar::PathCost costs(context.blocks(), world, inventory, context.world().player());
        auto chosen = costs.breaking({2, 65, 2}, {2.5f, 65, 3.5f}, true);
        require(chosen && chosen->slot == 4,
                "Equal mining speeds must retain the held slot instead of switching to the first-slot book");
        require(costs.conditions(book, {2.5f, 65, 3.5f}, true).efficiency == 0,
                "Stored book enchantments must not count as an equipped tool enchantment");
        if (creative) {
            inventory.assume({solar::ContainerKind::Inventory, 4}, miningItem("minecraft:diamond_sword"));
            chosen = costs.breaking({2, 65, 2}, {2.5f, 65, 3.5f}, true);
            require(chosen && chosen->item == "minecraft:air",
                    "Creative breaking with a sword must switch to an empty slot rather than a book");
        } else {
            inventory.assume({solar::ContainerKind::Inventory, 8}, miningItem("minecraft:iron_shovel"));
            chosen = costs.breaking({2, 65, 2}, {2.5f, 65, 3.5f}, true);
            require(chosen && chosen->slot == 8, "Dirt must select a faster shovel over a book or held torch");
            inventory.assume({solar::ContainerKind::Inventory, 7}, miningItem("minecraft:diamond_pickaxe"));
            inventory.assume({solar::ContainerKind::Inventory, 12}, miningItem("minecraft:iron_pickaxe", 5));
            chosen = costs.breaking({2, 64, 2}, {2.5f, 65, 3.5f}, true);
            require(chosen && chosen->slot == 12,
                    "Efficiency on a real pickaxe must still improve tool selection across the inventory");
            inventory.assume({solar::ContainerKind::Inventory, 4}, miningItem("minecraft:iron_shovel"));
            chosen = costs.breaking({2, 65, 2}, {2.5f, 65, 3.5f}, true);
            require(chosen && chosen->slot == 4, "Equally fast tools must not cause unnecessary slot changes");
        }
    }
}

void correctionsPreservePendingImpulse() {
    for (int correction : {0, 1, 2}) {
        Context context;
        context.flatChunk();
        context.position({2.5, 65, 2.5});
        solar::PathOptions options;
        options.allowJump = false;
        options.allowBreaking = false;
        require(context.teleporter().startPath({4.5, 65 + solar::kPlayerEyeHeight, 4.5}, options),
                "Correction fixture navigation must start");
        const auto historical = context.input();
        require(context.teleporter().pathActive(), "Correction fixture must retain an active route after its historical input");
        SetActorMotionPacket impulse;
        impulse.mRuntimeActorId = context.world().player().runtimeId;
        impulse.mMotion = {0.2f, 0.4f, 0.0f};
        impulse.mTick = static_cast<uint64_t>(historical.mTick);
        context.teleporter().observe(solar::PacketDirection::ServerToClient, impulse);
        if (correction == 2) {
            MovePlayerPacket teleport;
            teleport.mRuntimeActorId = static_cast<int64_t>(impulse.mRuntimeActorId);
            teleport.mPosition = historical.mPosition;
            teleport.mRotation = historical.mRotation;
            teleport.mMode = MovePlayerMode::Teleport;
            teleport.mOnGround = true;
            teleport.mTick = historical.mTick;
            context.teleporter().observe(solar::PacketDirection::ServerToClient, teleport);
        } else {
            CorrectPlayerMovePredictionPacket prediction;
            prediction.mPosition = historical.mPosition;
            prediction.mDelta = historical.mDelta;
            prediction.mOnGround = true;
            prediction.mTick = correction == 0 ? static_cast<uint64_t>(historical.mTick) : 0;
            context.teleporter().observe(solar::PacketDirection::ServerToClient, prediction);
        }
        const auto next = context.input();
        require(correction == 2 ? next.mDelta.y <= 0.1f : next.mDelta.y > 0.2f,
                correction == 2 ? "Hard teleport must discard pending knockback" :
                                  "Soft correction must preserve pending knockback for the next simulation tick");
        context.teleporter().stopPath();
    }
}
}

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--mountain") {
            mountainUsesNaturalSlope();
            return EXIT_SUCCESS;
        }
        jumpPolicy();
        arrivalConditions();
        placementPolicy();
        unloadedTerrainAndCancellation();
        protectedBlocks();
        responsiveRollingNavigation();
        mountainUsesNaturalSlope();
        verticalDiggingPolicies();
        miningToolSelection();
        correctionsPreservePendingImpulse();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
