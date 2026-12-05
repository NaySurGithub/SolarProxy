#include "Fixture.h"
#include "solar/interface/command/CommandDispatcher.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/RespawnPacket.h"

#include <cstdlib>
#include <algorithm>
#include <iostream>

namespace {
using pathfind_test::Context;
using pathfind_test::near;
using pathfind_test::require;

class OtherMovement final : public solar::Module {
public:
    OtherMovement() : Module({"fixture_movement", "Other Movement", solar::ModuleCategory::Movement,
                              "Offline movement conflict fixture", false, {}}) {}
};
SOLAR_MODULE(OtherMovement);

struct Fixture {
    Context context;
    std::shared_ptr<solar::ModuleConfig> config = std::make_shared<solar::ModuleConfig>();
    solar::ModuleHost host{context, config, context.logger()};
    solar::CommandDispatcher commands{context, host};
    solar::Module &module;

    explicit Fixture(bool creative = false) : context(creative), module(find()) {
        context.host(&host);
        context.flatChunk();
    }
    ~Fixture() { host.shutdown(); context.host(nullptr); }

    solar::Module &find() {
        auto *value = host.find("pathfind");
        require(value != nullptr, "Pathfind feature must register with ModuleHost");
        return *value;
    }

    void command(const std::string &arguments) {
        require(commands.handleChat(".pathfind " + arguments), "Pathfind command must be consumed");
    }

    void setting(const std::string &key, const std::string &value) {
        auto *setting = module.findSetting(key);
        require(setting != nullptr, "Missing Pathfind setting: " + key);
        host.setSetting(module, *setting, value);
    }

    void destination(double x, double y = 65, double z = 4.5) {
        solar::ShapeCanvas canvas{0};
        host.draw(canvas);
        const auto shape = canvas.shapes().find("pathfind:destination");
        require(shape != canvas.shapes().end(), "Enabled Pathfind must draw its destination marker");
        require(near(shape->second.position.x + 0.25, x) && near(shape->second.position.y - 0.1, y) &&
                near(shape->second.position.z + 0.25, z), "Module changed the commanded feet destination");
    }

    void statusContains(const std::string &text) {
        require(module.onForm(context), "Pathfind must provide a control menu");
        require(context.lastMenu.find(text) != std::string::npos, "Control menu must expose state: " + text);
    }

    template <class PacketType> void serverPacket(const PacketType &packet) {
        context.teleporter().observe(solar::PacketDirection::ServerToClient, packet);
        solar::PacketEvent event(solar::PacketDirection::ServerToClient, std::make_shared<PacketType>(packet), context);
        host.dispatch(event);
    }
};

void commandsAndSettings() {
    Fixture fixture;
    require(!fixture.host.isEnabled(fixture.module), "Pathfind should start disabled");
    fixture.command("goto 4.5 65 4.5");
    require(fixture.host.isEnabled(fixture.module) && fixture.context.teleporter().pathActive(),
            "Goto command must enable its task through ModuleHost");
    fixture.destination(4.5);
    const auto generation = fixture.context.teleporter().pathGeneration();
    fixture.command("status");
    require(fixture.context.teleporter().pathGeneration() == generation, "Status must not restart navigation");
    fixture.setting("sprint", "off");
    require(fixture.context.teleporter().pathGeneration() > generation,
            "Navigation setting change must restart the retained command with updated options");
    fixture.destination(4.5);
    const auto changed = fixture.context.teleporter().pathGeneration();
    fixture.setting("sprint", "off");
    require(fixture.context.teleporter().pathGeneration() == changed,
            "Assigning an identical setting value must not restart navigation");
    const auto jsonValue = json::parse("true");
    auto *sprint = fixture.module.findSetting("sprint");
    require(jsonValue && sprint && fixture.host.setSettingValue(fixture.module, *sprint, *jsonValue),
            "JSON setting setter must accept a valid toggle value");
    require(fixture.context.teleporter().pathGeneration() > changed,
            "JSON navigation setting change must notify Pathfind");
    fixture.destination(4.5);
    fixture.command("pause");
    require(!fixture.context.teleporter().pathActive(), "Pause command must suspend movement");
    fixture.statusContains("Paused");
    fixture.setting("placement", "on");
    require(!fixture.context.teleporter().pathActive(), "Settings update must preserve paused state");
    fixture.statusContains("Paused");
    fixture.command("resume");
    require(fixture.context.teleporter().pathActive(), "Resume command must restart paused movement");
    fixture.destination(4.5);
    fixture.command("stop");
    require(!fixture.context.teleporter().pathActive(), "Stop command must cancel movement immediately");
    fixture.host.tick();
    require(!fixture.host.isEnabled(fixture.module), "Stopped Pathfind must disable on the next tick");
}

void drawsNoShapes() {
    Fixture fixture(true);
    fixture.setting("breaking", "on");
    fixture.context.block({1, 65, 0}, "minecraft:stone");
    fixture.command("mine 1 65 0");
    solar::ShapeCanvas canvas{0};
    fixture.host.draw(canvas);
    require(canvas.shapes().empty(), "Pathfind must not draw debug shapes");
}

void resetsAndConflicts() {
    Fixture fixture;
    fixture.command("goto 4.5 65 4.5");
    RespawnPacket packet;
    packet.mPosition = fixture.context.world().player().position;
    packet.mRuntimeActorId = 999;
    packet.mState = RespawnPacket::State::ServerReady;
    fixture.serverPacket(packet);
    require(fixture.context.teleporter().pathActive(), "Another player's respawn must not cancel Pathfind");
    packet.mRuntimeActorId = fixture.context.world().player().runtimeId;
    packet.mState = RespawnPacket::State::ServerSearching;
    fixture.serverPacket(packet);
    require(fixture.context.teleporter().pathActive(), "Respawn search must not reset active navigation prematurely");
    packet.mState = RespawnPacket::State::ServerReady;
    fixture.serverPacket(packet);
    require(!fixture.context.teleporter().pathActive() && fixture.host.isEnabled(fixture.module),
            "World reset must cancel immediately and defer module disable until after packet dispatch");
    fixture.host.tick();
    require(!fixture.host.isEnabled(fixture.module), "World reset must disable Pathfind on the next tick");

    fixture.command("goto 4.5 65 4.5");
    auto *other = fixture.host.find("fixture_movement");
    require(other != nullptr, "Movement conflict fixture must be registered");
    fixture.host.setEnabled(*other, true);
    const auto before = fixture.context.world().player().position;
    const auto movements = std::count(fixture.context.playerPackets.begin(), fixture.context.playerPackets.end(),
                                     MinecraftPacketIds::MovePlayer);
    fixture.context.input();
    require(!fixture.context.teleporter().pathActive(), "Movement conflict must cancel before the next input drive");
    require(std::count(fixture.context.playerPackets.begin(), fixture.context.playerPackets.end(),
                       MinecraftPacketIds::MovePlayer) == movements &&
            near(fixture.context.world().player().position.x, before.x) &&
            near(fixture.context.world().player().position.z, before.z),
            "Conflicting movement must not take another navigation step");
    fixture.host.tick();
    fixture.statusContains("Paused");
    fixture.command("resume");
    require(!fixture.context.teleporter().pathActive(), "Resume must reject an active movement conflict");
    fixture.host.setEnabled(*other, false);
    fixture.command("resume");
    require(fixture.context.teleporter().pathActive(), "Navigation must resume after movement conflict is disabled");
}
}

int main() {
    try {
        commandsAndSettings();
        drawsNoShapes();
        resetsAndConflicts();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
