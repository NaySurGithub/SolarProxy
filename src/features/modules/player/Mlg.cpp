#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <chrono>
#include <cmath>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

const std::string kWaterBucket = "minecraft:water_bucket";
const std::string kEmptyBucket = "minecraft:bucket";
constexpr int kNetherDimension = 1;
constexpr double kGravity = 0.08;
constexpr double kDrag = 0.98;
constexpr double kHorizontalDrag = 0.98;
constexpr int kSimulationTicks = 200;
constexpr double kSampleStep = 0.4;
constexpr double kReach = 6.5;
constexpr std::chrono::milliseconds kRetry{300};
constexpr std::chrono::milliseconds kPickupWait{200};

BlockPos blockOf(double x, double y, double z) {
    return {static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), static_cast<int>(std::floor(z))};
}

bool airBlock(const std::string &name) {
    return name.empty() || name == "minecraft:air";
}

struct Landing {
    BlockPos block;
    double drop = 0.0;
};

class Mlg final : public Module {
public:
    Mlg()
        : Module({"mlg", "MLG", ModuleCategory::Player,
                  "Places a water bucket on the block you are about to land on, then picks it back up.", false,
                  {"waterbucket"}}),
          minFall_(decimal("min_fall", "Minimum Fall", 4.0, 3.0, 20.0, 1.0)),
          pickup_(toggle("pickup", "Pick Water Back Up", true)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            apply(event.context(), packet);
        });
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

private:
    void reset() {
        placed_ = false;
        waterAt_ = {};
        landedAt_.reset();
    }

    void apply(ModuleContext &context, const PlayerAuthInputPacket &input) {
        const auto &player = context.world().player();
        if (player.onGround || inLiquid(context)) {
            handleLanding(context);
            return;
        }
        if (input.mDelta.y >= 0.0f) {
            reset();
            return;
        }
        if (player.dimensionId == kNetherDimension || player.gliding) {
            return;
        }
        if (placed_ || (lastTry_ && Clock::now() - *lastTry_ < kRetry)) {
            return;
        }
        const auto landing = predictLanding(context, input);
        if (!landing || landing->drop < minFall_.value()) {
            return;
        }
        const auto above = blockNameAt(context.blocks(), landing->block.x, landing->block.y + 1, landing->block.z);
        if (above && liquidBlock(*above)) {
            return;
        }
        const auto feet = player.feetPosition();
        const double dx = landing->block.x + 0.5 - feet.x;
        const double dy = landing->block.y + 0.5 - feet.y;
        const double dz = landing->block.z + 0.5 - feet.z;
        if (std::sqrt(dx * dx + dy * dy + dz * dz) > kReach) {
            return;
        }
        lastTry_ = Clock::now();
        if (!useBucket(context, kWaterBucket, landing->block, {0.5f, 1.0f, 0.5f},
                       {landing->block.x + 0.5, landing->block.y + 1.0, landing->block.z + 0.5})) {
            return;
        }
        placed_ = true;
        waterAt_ = {landing->block.x, landing->block.y + 1, landing->block.z};
    }

    static bool inLiquid(ModuleContext &context) {
        const auto feet = context.world().player().feetPosition();
        const auto block = blockOf(feet.x, feet.y, feet.z);
        const auto name = blockNameAt(context.blocks(), block.x, block.y, block.z);
        return name && liquidBlock(*name);
    }

    static std::optional<Landing> predictLanding(ModuleContext &context, const PlayerAuthInputPacket &input) {
        const auto feet = context.world().player().feetPosition();
        double x = feet.x;
        double y = feet.y;
        double z = feet.z;
        const double startY = y;
        double velocityX = input.mDelta.x;
        double velocityY = input.mDelta.y;
        double velocityZ = input.mDelta.z;
        for (int tick = 0; tick < kSimulationTicks; ++tick) {
            velocityY = (velocityY - kGravity) * kDrag;
            const double previousX = x;
            const double previousY = y;
            const double previousZ = z;
            x += velocityX;
            y += velocityY;
            z += velocityZ;
            velocityX *= kHorizontalDrag;
            velocityZ *= kHorizontalDrag;
            const double travelX = x - previousX;
            const double travelY = y - previousY;
            const double travelZ = z - previousZ;
            const double length = std::sqrt(travelX * travelX + travelY * travelY + travelZ * travelZ);
            const int steps = std::max(1, static_cast<int>(std::ceil(length / kSampleStep)));
            for (int step = 1; step <= steps; ++step) {
                const double fraction = static_cast<double>(step) / steps;
                const auto block = blockOf(previousX + travelX * fraction, previousY + travelY * fraction,
                                           previousZ + travelZ * fraction);
                const auto name = blockNameAt(context.blocks(), block.x, block.y, block.z);
                if (!name) {
                    return std::nullopt;
                }
                if (airBlock(*name)) {
                    continue;
                }
                if (liquidBlock(*name)) {
                    return std::nullopt;
                }
                return Landing{block, startY - static_cast<double>(block.y + 1)};
            }
        }
        return std::nullopt;
    }

    static bool useBucket(ModuleContext &context, const std::string &bucket, const BlockPos &block,
                          const Vector3f &click, const CombatVec &lookAt) {
        auto &inventory = context.inventory();
        const auto slot = inventory.findSlot(0, Inventory::kHotbarSize, [&bucket](const ItemStack &item) {
            return item.mCount > 0 && itemIdentifier(item) == bucket;
        });
        if (!slot || !context.blocks().blockAt(block.x, block.y, block.z).found()) {
            return false;
        }
        const auto &player = context.world().player();
        const auto [yaw, pitch] = yawPitchTowards(lookAt - toCombatVec(player.position));
        auto look = context.teleporter().syntheticInput({player.position.x, player.position.y, player.position.z});
        look->mRotation = {static_cast<float>(pitch), static_cast<float>(yaw), static_cast<float>(yaw)};
        look->mInteractRotationX = static_cast<float>(pitch);
        look->mInteractRotationY = static_cast<float>(yaw);
        context.sendToServer(*look);
        const int current = inventory.selectedSlot();
        const auto item = inventory.item({ContainerKind::Inventory, *slot});
        if (*slot != current) {
            inventory.equip(*slot, true);
        }
        InventoryTransactionPacket use;
        use.mTransactionType = InventoryTransactionType::ItemUse;
        use.mActionType = static_cast<int32_t>(BlockUseKind::ClickBlock);
        use.mTriggerType = ItemUseTriggerType::PlayerInput;
        use.mBlockPosition = {block.x, block.y, block.z};
        use.mBlockFace = kBlockFaceUp;
        use.mHotbarSlot = *slot;
        use.mItemInHand = item;
        use.mPlayerPosition = player.position;
        use.mClickPosition = click;
        use.mClientInteractPrediction = ItemUsePredictedResult::Success;
        context.sendToServer(use);
        if (*slot != current) {
            inventory.equip(current, true);
        }
        return true;
    }

    void handleLanding(ModuleContext &context) {
        if (!placed_) {
            return;
        }
        if (!landedAt_) {
            landedAt_ = Clock::now();
            return;
        }
        if (Clock::now() - *landedAt_ < kPickupWait) {
            return;
        }
        if (pickup_.value()) {
            const auto name = blockNameAt(context.blocks(), waterAt_.x, waterAt_.y, waterAt_.z);
            if (name && liquidBlock(*name)) {
                useBucket(context, kEmptyBucket, waterAt_, {0.5f, 0.5f, 0.5f},
                          {waterAt_.x + 0.5, waterAt_.y + 0.5, waterAt_.z + 0.5});
            }
        }
        reset();
    }

    DecimalSetting &minFall_;
    ToggleSetting &pickup_;
    bool placed_ = false;
    BlockPos waterAt_;
    std::optional<Clock::time_point> landedAt_;
    std::optional<Clock::time_point> lastTry_;
};

SOLAR_MODULE(Mlg);

}
}
