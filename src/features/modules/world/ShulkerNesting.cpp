#include "solar/game/world/BlockWorld.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/ContainerOpenPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"

#include <optional>
#include <string>

namespace solar {
namespace {

constexpr uint32_t kNetworkFlag = 2;
const std::string kBarrel = "minecraft:barrel";
const std::string kShulkerSuffix = "shulker_box";

bool endsWith(const std::string &text, const std::string &suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

int stateNumber(const Tag &states, const std::string &key) {
    const auto *value = states.isCompound() ? states.get(key) : nullptr;
    if (value == nullptr) {
        return 0;
    }
    switch (value->getType()) {
    case Tag::Type::Byte:
        return value->asByte();
    case Tag::Type::Int:
        return value->asInt();
    default:
        return 0;
    }
}

class ShulkerNesting final : public Module {
public:
    ShulkerNesting()
        : Module({"shulker_nesting", "ShulkerNesting", ModuleCategory::World,
                  "Shows an opened shulker box as a barrel so shulker boxes can be put inside it.", false,
                  {"snest"}}) {
        onServerPacket<ContainerOpenPacket>([this](ContainerOpenPacket &packet, PacketEvent &event) {
            swap(event.context(), packet);
        });
        onServerPacket<ContainerClosePacket>([this](ContainerClosePacket &packet, PacketEvent &event) {
            restoreWindow(event.context(), packet.mWindowId);
        });
        onClientPacket<ContainerClosePacket>([this](ContainerClosePacket &packet, PacketEvent &event) {
            restoreWindow(event.context(), packet.mWindowId);
        });
    }

    void onDisable(ModuleContext &context) override {
        restore(context);
    }

private:
    static std::optional<uint32_t> openBarrel(const BlockPalette &palette) {
        std::optional<uint32_t> found;
        palette.forEachState([&found](uint32_t networkId, const BlockState &state) {
            if (!found && state.name == kBarrel && stateNumber(state.states, "facing_direction") == 1 &&
                stateNumber(state.states, "open_bit") != 0) {
                found = networkId;
            }
        });
        return found;
    }

    static void sendBlock(ModuleContext &context, const Vector3i &position, uint32_t runtimeId) {
        UpdateBlockPacket packet;
        packet.mBlockPosition = position;
        packet.mRuntimeId = runtimeId;
        packet.mFlags = kNetworkFlag;
        packet.mDataLayer = 0;
        context.sendToPlayer(packet);
    }

    void swap(ModuleContext &context, const ContainerOpenPacket &packet) {
        const auto &position = packet.mBlockPosition;
        const auto lookup = context.blocks().blockAt(position.x, position.y, position.z);
        if (!lookup.found() || !endsWith(lookup.state->name, kShulkerSuffix)) {
            return;
        }
        const auto barrel = openBarrel(context.blocks().palette());
        if (!barrel) {
            return;
        }
        restore(context);
        active_ = true;
        windowId_ = packet.mWindowId;
        position_ = position;
        runtimeId_ = lookup.networkId;
        sendBlock(context, position, *barrel);
    }

    void restoreWindow(ModuleContext &context, int8_t windowId) {
        if (active_ && windowId_ == windowId) {
            restore(context);
        }
    }

    void restore(ModuleContext &context) {
        if (!active_) {
            return;
        }
        active_ = false;
        uint32_t runtimeId = runtimeId_;
        const auto lookup = context.blocks().blockAt(position_.x, position_.y, position_.z);
        if (lookup.found()) {
            runtimeId = lookup.networkId;
        }
        sendBlock(context, position_, runtimeId);
    }

    bool active_ = false;
    int8_t windowId_ = 0;
    Vector3i position_;
    uint32_t runtimeId_ = 0;
};

SOLAR_MODULE(ShulkerNesting);

}
}
