#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

const std::string kWeb = "minecraft:web";
const std::string kCobweb = "minecraft:cobweb";
const std::string kHotbar = "Hotbar";
const std::string kInventory = "Inventory";

bool isWeb(const std::string &name) {
    return name == kWeb || name == kCobweb;
}

double centreDistanceSquared(const BlockPos &position, const CombatVec &to) {
    const double x = position.x + 0.5 - to.x;
    const double y = position.y + 0.5 - to.y;
    const double z = position.z + 0.5 - to.z;
    return x * x + y * y + z * z;
}

class AutoWeb final : public Module {
public:
    AutoWeb()
        : Module({"auto_web", "AutoWeb", ModuleCategory::Combat, "Places a cobweb inside the player you attack."}),
          hitsPerWeb_(integer("hits_per_web", "Hits Per Web", 5, 1, 10)),
          range_(decimal("range", "Range", 4.0, 1.0, 8.0, 0.5)),
          faceTarget_(choice("face_target", "Face Target " + chat::code('q') + "(Bypass Anticheat)",
                             {ServerAim::kOff, ServerAim::kServerSide, ServerAim::kClientSide, ServerAim::kPacketSpam},
                             ServerAim::kOff)),
          checkLos_(toggle("check_los", "Check Line of Sight " + chat::code('q') + "(Bypass Anticheat)", true)),
          takeFrom_(choice("take_from", "Take Items From", {kHotbar, kInventory}, kHotbar)) {
        const auto line = [](const std::string &name, const std::string &text) {
            return chat::gray() + "- " + chat::code('6') + name + chat::gray() + ": " + text;
        };
        setForm(chat::code('q') + "Shortcuts: " + chat::code('p') + "/autoweb on, /autoweb off\n" + chat::gray() +
                    "AutoWeb tries to place a cobweb inside a player when you attack them.\n" +
                    line("Hits Per Web", "Attack count between placements") + "\n" +
                    line("Range", "Max range to place a web") + "\n" +
                    line("Face Target", "Rotation mode used before placing") + "\n" +
                    line("Check Line of Sight", "Require a clear path to the placement") + "\n" +
                    line("Take Items From",
                         "Restrict to hotbar or move item from inventory when hotbar slot is free"),
                false);
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (const auto *target = clientAttackTarget(event.context(), packet)) {
                tryWeb(event.context(), *target);
            }
        });
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (aim_.apply(packet)) {
                event.markModified();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        cursor_ = context.automation().attackSerial;
        hits_ = 0;
        lastTarget_ = 0;
    }

    void onDisable(ModuleContext &) override {
        aim_.reset();
    }

    void onClickTick(ModuleContext &context) override {
        for (const auto &attack : attacksSince(context, cursor_)) {
            if (const auto *target = context.world().entity(attack.target)) {
                tryWeb(context, *target);
            }
        }
    }

private:
    std::optional<int> webSlot(ModuleContext &context) const {
        auto &inventory = context.inventory();
        const auto web = [](const ItemStack &item) {
            return isWeb(itemIdentifier(item));
        };
        if (const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, web)) {
            return slot;
        }
        if (takeFrom_.value() != kInventory) {
            return std::nullopt;
        }
        const auto from = inventory.findSlot(Inventory::kHotbarSize, Inventory::kInventorySize, web);
        if (!from) {
            return std::nullopt;
        }
        const int to = inventory.emptyHotbarSlot().value_or(inventory.selectedSlot());
        inventory.moveToHotbar(*from, to);
        return to;
    }

    static std::vector<BlockPos> candidates(ModuleContext &context, const Entity &target) {
        const auto feet = toCombatVec(target.feetPosition());
        const double half = kDefaultEntityWidth / 2.0;
        const int minX = static_cast<int>(std::floor(feet.x - half));
        const int maxX = static_cast<int>(std::ceil(feet.x + half)) - 1;
        const int minY = static_cast<int>(std::floor(feet.y));
        const int maxY = static_cast<int>(std::ceil(feet.y + kDefaultEntityHeight)) - 1;
        const int minZ = static_cast<int>(std::floor(feet.z - half));
        const int maxZ = static_cast<int>(std::ceil(feet.z + half)) - 1;
        std::vector<BlockPos> result;
        for (int x = minX; x <= maxX; ++x) {
            for (int y = minY; y <= maxY; ++y) {
                for (int z = minZ; z <= maxZ; ++z) {
                    const auto lookup = context.blocks().blockAt(x, y, z);
                    if (!lookup.found()) {
                        continue;
                    }
                    if (isWeb(lookup.state->name)) {
                        break;
                    }
                    if (lookup.state->name == "minecraft:air") {
                        result.push_back({x, y, z});
                    }
                }
            }
        }
        const CombatVec centre{feet.x, feet.y + kDefaultEntityHeight / 2.0, feet.z};
        std::sort(result.begin(), result.end(), [&centre](const BlockPos &left, const BlockPos &right) {
            return centreDistanceSquared(left, centre) < centreDistanceSquared(right, centre);
        });
        return result;
    }

    void tryWeb(ModuleContext &context, const Entity &target) {
        if (context.friends().contains(target)) {
            return;
        }
        if (target.runtimeId != lastTarget_) {
            hits_ = 0;
            lastTarget_ = target.runtimeId;
        }
        if (++hits_ % std::max(1, hitsPerWeb_.value()) != 0) {
            return;
        }
        const auto slot = webSlot(context);
        if (!slot) {
            return;
        }
        const CombatVec eye = toCombatVec(context.world().player().position);
        const double reach = std::clamp(range_.value(), 0.0, 8.0);
        for (const auto &candidate : candidates(context, target)) {
            const auto support = findSupport(context.blocks(), candidate, [&](const BlockSupport &value) {
                const CombatVec clicked = toCombatVec(value.point());
                const CombatVec delta = eye - clicked;
                return delta.dot(delta) <= reach * reach && (!checkLos_.value() || sightClear(context, eye, clicked));
            });
            if (!support) {
                continue;
            }
            aim_.face(context, toCombatVec(support->point()), faceTarget_.value());
            place(context, *slot, *support);
            return;
        }
    }

    static void place(ModuleContext &context, int slot, const BlockSupport &support) {
        auto &inventory = context.inventory();
        const int original = inventory.selectedSlot();
        const auto item = inventory.item({ContainerKind::Inventory, slot});
        inventory.equip(slot, true);
        context.sendToServer(placeTransaction(support, slot, item, context.world().player().position));
        context.flushServer();
        if (original != slot) {
            inventory.equip(original, true);
        }
    }

    IntegerSetting &hitsPerWeb_;
    DecimalSetting &range_;
    ChoiceSetting &faceTarget_;
    ToggleSetting &checkLos_;
    ChoiceSetting &takeFrom_;
    ServerAim aim_;
    uint64_t cursor_ = 0;
    uint64_t lastTarget_ = 0;
    int64_t hits_ = 0;
};

SOLAR_MODULE(AutoWeb);

}
}
