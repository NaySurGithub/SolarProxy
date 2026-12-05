#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/BlockActorDataPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/OpenSignPacket.h"

#include <array>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kTextLimit = 60;
constexpr size_t kSettingLimit = 120;
constexpr std::chrono::seconds kPlacementWindow{3};
constexpr int32_t kDefaultColour = -16777216;
const std::string kBlockActorId = "Sign";
constexpr std::array<const char *, 12> kWoods = {"oak",     "spruce",  "birch",    "jungle",
                                                 "acacia",  "dark_oak", "crimson", "warped",
                                                 "mangrove", "cherry",  "pale_oak", "bamboo"};

std::string replaceAll(std::string text, const std::string &from, const std::string &to) {
    size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
    return text;
}

std::string escape(const std::string &value) {
    return replaceAll(value, "\n", "\\n");
}

std::string normalise(const std::string &value) {
    auto text = replaceAll(value, "\\n", "\n");
    if (text.size() > kTextLimit) {
        text.resize(kTextLimit);
    }
    return text;
}

bool isSign(const std::string &name) {
    for (const auto *wood : kWoods) {
        if (name == std::string("minecraft:") + wood + "_sign") {
            return true;
        }
    }
    return false;
}

Tag encodeSide(const std::string &text) {
    Tag side = Tag::ofCompound();
    side.putInt("SignTextColor", kDefaultColour);
    side.putByte("IgnoreLighting", 0);
    side.putString("Text", text);
    side.putString("TextOwner", "");
    return side;
}

Tag encodeSign(const Vector3i &position, const std::string &front, const std::string &back) {
    Tag sign = Tag::ofCompound();
    sign.putString("id", kBlockActorId);
    sign.putByte("IsWaxed", 0);
    sign.put("FrontText", encodeSide(front));
    sign.put("BackText", encodeSide(back));
    sign.putInt("x", position.x);
    sign.putInt("y", position.y);
    sign.putInt("z", position.z);
    return sign;
}

class AutoSign final : public Module {
public:
    AutoSign()
        : Module({"auto_sign", "AutoSign", ModuleCategory::World, "Write saved text on signs you place"}),
          text_(text("text", "Message", "", kSettingLimit)) {
        setUsages({"text <text...>"});
        setForm("Write saved text on signs you place. Use \\n to start a new line.", false);
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemUse &&
                packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickBlock)) {
                track(event.context(), packet);
            }
        });
        onServerPacket<OpenSignPacket>([this](OpenSignPacket &packet, PacketEvent &event) {
            if (write(event.context(), packet)) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        pending_.reset();
        if (normalise(text_.value()).empty()) {
            context.message(chat::red() + trf(context, "Set the {0} message first: {1}", {"AutoSign", chat::code('6') + ".autosign text <message>"}));
        }
    }

    void onDisable(ModuleContext &) override {
        pending_.reset();
    }

    void onSettingsChanged(ModuleContext &) override {
        pending_.reset();
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        if (arguments.front() != "text") {
            return false;
        }
        std::string body;
        for (size_t index = 1; index < arguments.size(); ++index) {
            body += (body.empty() ? "" : " ") + arguments[index];
        }
        const auto value = normalise(body);
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, text_, escape(value));
        }
        pending_.reset();
        context.message(chat::green() + trf(context, "{0} text set to {1}.", {"AutoSign", chat::code('f') + escape(value) + chat::green()}));
        return true;
    }

private:
    struct Placement {
        Vector3i position;
        int dimension = 0;
        Clock::time_point expiry;
    };

    void track(ModuleContext &context, const InventoryTransactionPacket &packet) {
        if (!isSign(itemIdentifier(packet.mItemInHand)) || packet.mBlockFace < 0 || packet.mBlockFace > 5) {
            return;
        }
        const auto placed = faceOffset({packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z},
                                       packet.mBlockFace);
        pending_ = Placement{{placed.x, placed.y, placed.z},
                             context.world().player().dimensionId,
                             Clock::now() + kPlacementWindow};
    }

    bool write(ModuleContext &context, const OpenSignPacket &packet) {
        const auto message = normalise(text_.value());
        if (message.empty() || !pending_ || Clock::now() >= pending_->expiry) {
            return false;
        }
        const auto &position = pending_->position;
        if (pending_->dimension != context.world().player().dimensionId || position.x != packet.mPosition.x ||
            position.y != packet.mPosition.y || position.z != packet.mPosition.z) {
            return false;
        }
        pending_.reset();
        BlockActorDataPacket update;
        update.mBlockPosition = packet.mPosition;
        update.mData = encodeSign(packet.mPosition, packet.mFrontSide ? message : "",
                                  packet.mFrontSide ? "" : message);
        context.sendToServer(update);
        return true;
    }

    TextSetting &text_;
    std::optional<Placement> pending_;
};

SOLAR_MODULE(AutoSign);

}
}
