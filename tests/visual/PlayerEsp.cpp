#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleHost.h"

#include "../pathfinding/Fixture.h"
#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"

#include <fstream>
#include <iostream>
#include <map>

namespace {

using pathfind_test::near;
using pathfind_test::require;

class Context final : public pathfind_test::Context {
public:
    solar::FriendList &friends() override {
        return friends_;
    }

    void sendToPlayer(const Packet &packet) override {
        if (packet.getId() == MinecraftPacketIds::AddActor) {
            actor = static_cast<const AddActorPacket &>(packet);
            ++spawns;
            merge(actor.mMetadata);
        } else if (packet.getId() == MinecraftPacketIds::SetActorData) {
            const auto &update = static_cast<const SetActorDataPacket &>(packet);
            if (update.mRuntimeActorId == actor.mRuntimeActorId) {
                ++updates;
                merge(update.mMetadata);
            }
        } else if (packet.getId() == MinecraftPacketIds::RemoveActor) {
            ++removals;
        } else if (packet.getId() == MinecraftPacketIds::MoveActorAbsolute) {
            lastMove = static_cast<const MoveActorAbsolutePacket &>(packet);
        }
    }

    void merge(const EntityDataMap &data) {
        for (const auto &entry : data.mEntries) {
            metadata[entry.mId] = entry;
        }
    }

    AddActorPacket actor;
    MoveActorAbsolutePacket lastMove;
    std::map<int32_t, EntityDataEntry> metadata;
    int spawns = 0;
    int updates = 0;
    int removals = 0;

private:
    solar::FriendList friends_;
};

EntityDataEntry dimension(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

struct Fixture {
    Context context;
    std::shared_ptr<solar::ModuleConfig> config = std::make_shared<solar::ModuleConfig>();
    solar::ModuleHost host{context, config, context.logger()};
    solar::Module *esp = host.find("player_esp");
    std::ofstream samples;

    explicit Fixture(const char *output) {
        require(esp != nullptr, "PlayerESP did not register");
        context.host(&host);
        AddPlayerPacket player;
        player.mRuntimeActorId = 42;
        player.mUsername = "Fixture";
        player.mPosition = {2, 65 + solar::kPlayerEyeHeight, 2};
        player.mMetadata.mEntries = {dimension(solar::kEntityWidthKey, 0.6f), dimension(solar::kEntityHeightKey, 1.8f)};
        context.worldPacket(player);
        host.setEnabled(*esp, true);
        host.tick();
        if (output != nullptr) {
            samples.open(output);
            require(samples.good(), "Cannot open pack verification samples");
            samples << "case,scale,mark,skin,width,height,depth,half\n";
        }
    }

    ~Fixture() {
        host.shutdown();
        context.host(nullptr);
    }

    void setting(solar::Module &module, const std::string &id, const std::string &value) {
        auto *setting = module.findSetting(id);
        require(setting != nullptr, "Missing module setting: " + id);
        host.setSetting(module, *setting, value);
    }

    void size(const char *label, double width, double height, double depth, bool half) {
        const auto &metadata = context.metadata;
        const auto scale = metadata.at(solar::kEntityScaleKey).mFloatValue;
        const auto mark = metadata.at(solar::kEntityMarkVariantKey).mIntValue;
        const auto skin = metadata.at(solar::kEntitySkinIdKey).mIntValue;
        require(near(0.6 * scale, width) && near(1.8 * scale * (mark / 2) / 10000.0, height) &&
                    near(0.6 * scale * skin / 10000.0, depth),
                std::string(label) + ": rendered bounds do not match the target hitbox");
        require((mark % 2 == 1) == half, "Half mode was lost when encoding height");
        require(metadata.at(solar::kEntityWidthKey).mFloatValue == 0 &&
                    metadata.at(solar::kEntityHeightKey).mFloatValue == 0,
                "Visual dimensions created an interactable collision box");
        require(context.spawns == 1 && context.removals == 0, "Appearance updates respawned the ESP actor");
        if (samples.is_open()) {
            samples << label << ',' << scale << ',' << mark << ',' << skin << ',' << width << ',' << height << ','
                    << depth << ',' << half << '\n';
        }
    }
};

void hitboxChanges(const char *output) {
    Fixture fixture(output);
    fixture.size("standing", 0.6, 1.8, 0.6, false);
    fixture.host.tick();
    require(fixture.context.updates == 0, "Unchanged hitboxes generated redundant metadata updates");

    SetActorDataPacket resize;
    resize.mRuntimeActorId = 42;
    resize.mMetadata.mEntries = {dimension(solar::kEntityWidthKey, 1.2f), dimension(solar::kEntityHeightKey, 1.5f)};
    fixture.context.worldPacket(resize);
    fixture.host.tick();
    fixture.size("resized", 1.2, 1.5, 1.2, false);
    require(fixture.context.updates == 1, "Server hitbox change did not update the existing ESP");

    auto *hitbox = fixture.host.find("hit_box");
    require(hitbox != nullptr, "HitBox fixture did not register");
    fixture.setting(*hitbox, "x", "2");
    fixture.setting(*hitbox, "y", "3");
    fixture.setting(*hitbox, "z", "2.5");
    fixture.host.setEnabled(*hitbox, true);
    fixture.host.tick();
    fixture.size("expanded", 3.2, 4.5, 3.7, false);

    fixture.setting(*fixture.esp, "mode", "Half");
    fixture.host.tick();
    fixture.size("expanded_half", 3.2, 4.5, 3.7, true);
    require(near(fixture.context.lastMove.mPosition.y, 65), "Half box no longer follows the target's feet");

    fixture.context.friends().add("Fixture");
    fixture.host.tick();
    fixture.size("friend_half", 3.2, 4.5, 3.7, true);
    require(fixture.context.metadata.at(solar::kEntityVariantKey).mIntValue == 0x14B414,
            "Friend colour update lost its expected RGB value");

    fixture.setting(*fixture.esp, "through_walls", "off");
    fixture.host.tick();
    require(fixture.context.removals == 1, "Turning off Through Walls did not remove its visual actor");
    solar::ShapeCanvas canvas{0};
    fixture.host.draw(canvas);
    const auto found = canvas.shapes().find("player_esp:esp:42");
    require(found != canvas.shapes().end(), "Non-through-wall ESP box is missing");
    require(near(found->second.bounds.x, 3.2) && near(found->second.bounds.y, 2.25) &&
                near(found->second.bounds.z, 3.7),
            "ESP modes disagree about the effective Half hitbox");

    fixture.setting(*fixture.esp, "through_walls", "on");
    fixture.host.tick();
    fixture.host.setEnabled(*fixture.esp, false);
    require(fixture.context.removals == 2, "Disabling PlayerESP left a visual actor behind");
}

}

int main(int argc, char **argv) {
    try {
        hitboxChanges(argc == 2 ? argv[1] : nullptr);
        std::cout << "PlayerESP hitbox dimensions, live updates, Half mode and actor cleanup passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
