#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"

#include <cmath>
#include <cstdint>
#include <set>
#include <tuple>

namespace solar {
namespace {

constexpr uint32_t kNetworkFlag = 2;
constexpr int32_t kNausea = 9;
const std::string kPortal = "minecraft:portal";

class PortalInventory final : public Module {
public:
    PortalInventory()
        : Module({"portal_inventory", "PortalInventory", ModuleCategory::Misc,
                  "Stops the portal effect and lets you open your inventory while standing in a nether portal.", false,
                  {"portalinv"}}),
          nausea_(toggle("no_nausea", "No Nausea", true)) {
        nausea_.setHint("Also hide the nausea effect");
        onServerPacket<MobEffectPacket>([this](MobEffectPacket &packet, PacketEvent &event) {
            if (nausea_.value() && packet.mEffectId == kNausea && packet.mEvent != MobEffectPacket::Event::Remove &&
                packet.mRuntimeActorId == event.context().world().player().runtimeId) {
                event.cancel();
            }
        });
        onServerPacket<UpdateBlockPacket>([this](UpdateBlockPacket &packet, PacketEvent &event) {
            if (packet.mDataLayer != 0) {
                return;
            }
            const Key key{packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z};
            if (hidden_.count(key) == 0) {
                return;
            }
            if (isPortal(event.context(), packet.mRuntimeId)) {
                packet.mRuntimeId = event.context().blocks().airNetworkId();
                event.markModified();
            } else {
                hidden_.erase(key);
            }
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &) {
            hidden_.clear();
        });
    }

    void onDisable(ModuleContext &context) override {
        for (const auto &key : hidden_) {
            restore(context, key);
        }
        hidden_.clear();
    }

    void onTick(ModuleContext &context) override {
        const auto feet = context.world().player().feetPosition();
        const int baseX = static_cast<int>(std::floor(feet.x));
        const int baseY = static_cast<int>(std::floor(feet.y));
        const int baseZ = static_cast<int>(std::floor(feet.z));
        std::set<Key> wanted;
        for (int x = baseX - 1; x <= baseX + 1; ++x) {
            for (int y = baseY - 1; y <= baseY + 2; ++y) {
                for (int z = baseZ - 1; z <= baseZ + 1; ++z) {
                    const auto lookup = context.blocks().blockAt(x, y, z);
                    if (lookup.found() && lookup.state->name == kPortal) {
                        wanted.insert({x, y, z});
                    }
                }
            }
        }
        for (auto it = hidden_.begin(); it != hidden_.end();) {
            if (wanted.count(*it) == 0) {
                restore(context, *it);
                it = hidden_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto &key : wanted) {
            if (hidden_.insert(key).second) {
                send(context, key, context.blocks().airNetworkId());
            }
        }
    }

private:
    using Key = std::tuple<int, int, int>;

    static bool isPortal(ModuleContext &context, uint32_t networkId) {
        const auto *state = context.blocks().palette().state(networkId);
        return state != nullptr && state->name == kPortal;
    }

    static void send(ModuleContext &context, const Key &key, uint32_t networkId) {
        UpdateBlockPacket packet;
        packet.mBlockPosition = {std::get<0>(key), std::get<1>(key), std::get<2>(key)};
        packet.mRuntimeId = networkId;
        packet.mFlags = kNetworkFlag;
        packet.mDataLayer = 0;
        context.sendToPlayer(packet);
    }

    static void restore(ModuleContext &context, const Key &key) {
        const auto real = context.blocks().networkId(std::get<0>(key), std::get<1>(key), std::get<2>(key));
        if (real) {
            send(context, key, *real);
        }
    }

    ToggleSetting &nausea_;
    std::set<Key> hidden_;
};

SOLAR_MODULE(PortalInventory);

}
}
