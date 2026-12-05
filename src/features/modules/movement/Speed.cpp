#include "solar/core/ChatStyle.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr float kDefaultMovement = 0.1f;
const std::string kMovementAttribute = "minecraft:movement";

void sendMovement(ModuleContext &context, float value) {
    const auto &player = context.world().player();
    AttributeData attribute;
    attribute.mName = kMovementAttribute;
    attribute.mValue = value;
    attribute.mMaximum = std::numeric_limits<float>::max();
    attribute.mDefaultMaximum = std::numeric_limits<float>::max();
    attribute.mDefaultValue = kDefaultMovement;
    UpdateAttributesPacket packet;
    packet.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
    packet.mAttributes.push_back(attribute);
    packet.mTick = player.tick;
    context.sendToPlayer(packet);
}

class Speed final : public Module {
public:
    Speed()
        : Module({"speed", "Speed", ModuleCategory::Movement, "Multiplies your movement speed client side."}),
          amount_(decimal("amount", "Amount", 1.3, 0.1, 10.0, 0.1)) {
        setArrayInfo({"amount"});
        setUsages({"<amount>"});
        setForm(chat::gray() + "Speed multiplies your movement speed client side.\n" + chat::gray() + "Shortcuts: " +
                    chat::code('6') + ".speed <0.1-10>" + chat::gray() + ", " + chat::code('6') + ".speed off",
                false);
        onServerPacket<UpdateAttributesPacket>([this](UpdateAttributesPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId != static_cast<int64_t>(event.context().world().player().runtimeId)) {
                return;
            }
            bool found = false;
            for (auto &attribute : packet.mAttributes) {
                if (attribute.mName == kMovementAttribute) {
                    serverMovement_ = attribute.mValue;
                    attribute.mValue = boosted();
                    attribute.mMaximum = std::numeric_limits<float>::max();
                    found = true;
                }
            }
            if (found) {
                event.markModified();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        sendMovement(context, boosted());
    }

    void onDisable(ModuleContext &context) override {
        sendMovement(context, serverMovement_);
    }

    void onSettingsChanged(ModuleContext &context) override {
        sendMovement(context, boosted());
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        double amount = 0.0;
        try {
            size_t used = 0;
            amount = std::stod(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        std::ostringstream text;
        text << amount;
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, amount_, text.str());
            host->setEnabled(*this, true);
        }
        context.message(chat::code('6') + trf(context, "{0} has been set to {1}!", {"Speed", chat::code('6') + text.str()}));
        return true;
    }

private:
    float boosted() const {
        return serverMovement_ * static_cast<float>(amount_.value());
    }

    DecimalSetting &amount_;
    float serverMovement_ = kDefaultMovement;
};

SOLAR_MODULE(Speed);

}
}
