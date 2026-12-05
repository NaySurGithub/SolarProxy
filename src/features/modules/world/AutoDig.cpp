#include "solar/core/ChatStyle.h"
#include "solar/game/pathfinding/BlockBreaking.h"
#include "solar/game/pathfinding/BlockCollisions.h"
#include "solar/game/pathfinding/PathCost.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockInteractor.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/XraySelection.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr double kMinimumRange = 1.0;
constexpr double kMaximumRange = 6.0;
constexpr int64_t kSwingIntervalTicks = 6;
constexpr int64_t kRequeueDelayTicks = 4;
constexpr double kHalfWidth = 0.3;
constexpr double kHeight = 1.8;
constexpr double kEyeHeight = 1.62;
constexpr double kPi = 3.14159265358979323846;
constexpr int kInventoryWindow = 0;
constexpr int kEfficiency = 15;
const std::string kAllBlocks = "All";
const std::string kOresOnly = "Ores";
const std::string kXrayList = "Xray List";
const std::string kMineSwing = "mine";
const std::array<PlayerAuthInputData, 14> kStanceTransitions = {
    PlayerAuthInputData::StartSneaking,   PlayerAuthInputData::StopSneaking,  PlayerAuthInputData::StartSwimming,
    PlayerAuthInputData::StopSwimming,    PlayerAuthInputData::StartGliding,  PlayerAuthInputData::StopGliding,
    PlayerAuthInputData::StartCrawling,   PlayerAuthInputData::StopCrawling,  PlayerAuthInputData::StartSpinAttack,
    PlayerAuthInputData::StopSpinAttack,  PlayerAuthInputData::StartSprinting, PlayerAuthInputData::StopSprinting,
    PlayerAuthInputData::StartFlying,     PlayerAuthInputData::StopFlying};

struct View {
    std::array<double, 3> eye{};
    double yaw = 0.0;
    double pitch = 0.0;
};

std::array<double, 3> direction(double yaw, double pitch) {
    const double yawRadians = yaw * kPi / 180.0;
    const double pitchRadians = pitch * kPi / 180.0;
    return {-std::sin(yawRadians) * std::cos(pitchRadians), -std::sin(pitchRadians),
            std::cos(yawRadians) * std::cos(pitchRadians)};
}

struct RayAxis {
    int step = 0;
    double next = std::numeric_limits<double>::infinity();
    double delta = std::numeric_limits<double>::infinity();
};

RayAxis rayAxis(double origin, double value) {
    if (value == 0.0) {
        return {};
    }
    const double cell = std::floor(origin);
    if (value > 0.0) {
        return {1, (cell + 1.0 - origin) / value, 1.0 / value};
    }
    return {-1, (origin - cell) / -value, -1.0 / value};
}

bool hasFlag(const PlayerAuthInputPacket &input, PlayerAuthInputData flag) {
    return input.hasInputFlag(static_cast<int32_t>(flag));
}

bool fluid(const std::string &name) {
    return name.find("lava") != std::string::npos || name.find("water") != std::string::npos;
}

MiningConditions conditionsFor(const ItemStack &item) {
    MiningConditions conditions;
    conditions.heldItem = itemIdentifier(item);
    if (toolKindOf(conditions.heldItem) != ToolKind::None) {
        conditions.efficiency = enchantmentLevel(item, kEfficiency);
    }
    return conditions;
}

class AutoDig final : public Module {
public:
    AutoDig()
        : Module({"auto_dig", "AutoDig", ModuleCategory::World, "Automatically break the block you are looking at"}),
          range_(decimal("range", "Range", 4.5, kMinimumRange, kMaximumRange, 0.5)),
          walkForward_(toggle("walk_forward", "Walk Forward", false)),
          autoTool_(toggle("auto_tool", "Auto Tool", true)), safe_(toggle("safe", "Safe", true)),
          blocks_(choice("blocks", "Blocks", {kAllBlocks, kOresOnly, kXrayList}, kAllBlocks)) {
        setUsages({"range <distance>", "walk <on|off|toggle>"});
        autoTool_.setHint("Holds the fastest tool in your hotbar for each block");
        safe_.setHint("Skips blocks next to lava or water and the block under your feet");
        blocks_.setHint("All, only ores, or only the blocks picked for Xray (.blocks)");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            tick(context, packet);
            if (walk(context, packet)) {
                event.markModified();
            }
        });
    }

    void onDisable(ModuleContext &context) override {
        drop(context);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        auto *host = context.moduleHost();
        if (host == nullptr || arguments.size() < 2) {
            return false;
        }
        if (arguments.front() == "range") {
            double value = 0.0;
            try {
                value = std::stod(arguments[1]);
            } catch (const std::exception &) {
                return false;
            }
            value = std::clamp(value, kMinimumRange, kMaximumRange);
            host->setSetting(*this, range_, std::to_string(value));
            context.message(chat::code('6') + trf(context, "{0} Range has been set to {1}!", {"AutoDig", chat::code('6') + range_.valueText()}));
            return true;
        }
        if (arguments.front() == "walk") {
            std::string state = arguments[1];
            std::transform(state.begin(), state.end(), state.begin(), [](unsigned char character) {
                return static_cast<char>(std::tolower(character));
            });
            const bool enabled = state == "toggle" ? !walkForward_.value() : state == "on";
            host->setSetting(*this, walkForward_, enabled ? "on" : "off");
            context.message(chat::code('6') + trf(context, "{0} Walk Forward has been set to {1}!",
                                                   {"AutoDig", (enabled ? chat::green() + tr(context, "true") : chat::red() + tr(context, "false")) + chat::code('6')}));
            return true;
        }
        return false;
    }

private:
    static View bodyView(ModuleContext &context, const PlayerAuthInputPacket &input) {
        const auto &freeCam = context.automation().freeCam;
        if (freeCam.active) {
            return {{freeCam.origin[0], freeCam.origin[1], freeCam.origin[2]}, freeCam.yaw, freeCam.pitch};
        }
        return {{input.mPosition.x, input.mPosition.y, input.mPosition.z}, input.mRotation.y, input.mRotation.x};
    }

    static bool ready(ModuleContext &context, const PlayerAuthInputPacket &input) {
        if (hasFlag(input, PlayerAuthInputData::PerformItemInteraction) || context.automation().eating) {
            return false;
        }
        const auto &open = context.inventory().openContainer();
        return !(open && open->windowId != kInventoryWindow);
    }

    static bool solid(ModuleContext &context, const BlockPos &position, const std::string &name) {
        if (name.empty() || name == "minecraft:air" || liquidBlock(name)) {
            return false;
        }
        const auto lookup = context.blocks().blockAt(position.x, position.y, position.z);
        if (!lookup.found()) {
            return true;
        }
        const auto &table = BlockCollisions::shared();
        const auto *state = table.find(lookup.state->hash);
        if (state == nullptr) {
            return true;
        }
        std::vector<CollisionBox> boxes;
        table.boxes(*state, position.x, position.y, position.z,
                    [](int32_t, int32_t, int32_t) -> const CollisionState * {
                        return nullptr;
                    },
                    boxes);
        return !boxes.empty();
    }

    static std::optional<BlockPos> lookTarget(ModuleContext &context, const View &view, double reach) {
        const auto ray = direction(view.yaw, view.pitch);
        BlockPos cell{static_cast<int>(std::floor(view.eye[0])), static_cast<int>(std::floor(view.eye[1])),
                      static_cast<int>(std::floor(view.eye[2]))};
        auto x = rayAxis(view.eye[0], ray[0]);
        auto y = rayAxis(view.eye[1], ray[1]);
        auto z = rayAxis(view.eye[2], ray[2]);
        for (double travelled = 0.0; travelled <= reach;) {
            const auto name = blockNameAt(context.blocks(), cell.x, cell.y, cell.z);
            if (name) {
                if (*name == "minecraft:bedrock" || *name == "minecraft:barrier" ||
                    *name == "minecraft:invisible_bedrock") {
                    return std::nullopt;
                }
                if (solid(context, cell, *name)) {
                    return cell;
                }
            }
            if (x.next <= y.next && x.next <= z.next) {
                travelled = x.next;
                x.next += x.delta;
                cell.x += x.step;
            } else if (y.next <= z.next) {
                travelled = y.next;
                y.next += y.delta;
                cell.y += y.step;
            } else {
                travelled = z.next;
                z.next += z.delta;
                cell.z += z.step;
            }
        }
        return std::nullopt;
    }

    void tick(ModuleContext &context, const PlayerAuthInputPacket &input) {
        if (!ready(context, input)) {
            drop(context);
            return;
        }
        const double reach = std::clamp(range_.value(), kMinimumRange, kMaximumRange);
        const auto view = bodyView(context, input);
        auto target = lookTarget(context, view, reach);
        if (target && !allowed(context, view, *target)) {
            target.reset();
        }
        if (!target) {
            drop(context);
            return;
        }
        const int64_t tick = input.mTick;
        if (!target_ || !(*target_ == *target)) {
            drop(context);
            queue(context, *target, tick);
            return;
        }
        if (*breaking_) {
            waitUntil_ = 0;
            if (tick >= nextSwing_) {
                nextSwing_ = tick + kSwingIntervalTicks;
                swing(context);
            }
            return;
        }
        if (waitUntil_ == 0) {
            waitUntil_ = tick + kRequeueDelayTicks;
            return;
        }
        if (tick >= waitUntil_) {
            queue(context, *target, tick);
        }
    }

    bool allowed(ModuleContext &context, const View &view, const BlockPos &target) const {
        const auto name = blockNameAt(context.blocks(), target.x, target.y, target.z);
        if (!name) {
            return false;
        }
        const auto &mode = blocks_.value();
        if (mode == kOresOnly && !xray::isOre(*name)) {
            return false;
        }
        if (mode == kXrayList) {
            const auto *xray = context.moduleHost() == nullptr ? nullptr : context.moduleHost()->find("xray");
            if (xray == nullptr || !xray::selectionOf(*xray).configured(*name)) {
                return false;
            }
        }
        if (!safe_.value()) {
            return true;
        }
        const int feetY = static_cast<int>(std::floor(view.eye[1] - kEyeHeight + 0.01));
        if (target.x == static_cast<int>(std::floor(view.eye[0])) &&
            target.z == static_cast<int>(std::floor(view.eye[2])) && target.y == feetY - 1) {
            return false;
        }
        static const std::array<std::array<int, 3>, 6> kSides = {
            {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
        for (const auto &side : kSides) {
            const auto neighbour =
                blockNameAt(context.blocks(), target.x + side[0], target.y + side[1], target.z + side[2]);
            if (neighbour && fluid(*neighbour)) {
                return false;
            }
        }
        return true;
    }

    void holdBestTool(ModuleContext &context, const BlockPos &target) const {
        const auto name = blockNameAt(context.blocks(), target.x, target.y, target.z);
        if (!autoTool_.value() || !name) {
            return;
        }
        auto &inventory = context.inventory();
        float best = destroyProgressPerTick(*name, conditionsFor(inventory.heldItem()));
        std::optional<int> found;
        for (int slot = 0; slot < Inventory::kHotbarSize; ++slot) {
            const auto &item = inventory.item({ContainerKind::Inventory, slot});
            if (item.isAir() || item.mCount <= 0 || toolKindOf(itemIdentifier(item)) == ToolKind::None) {
                continue;
            }
            const float progress = destroyProgressPerTick(*name, conditionsFor(item));
            if (progress > best) {
                best = progress;
                found = slot;
            }
        }
        if (found && *found != inventory.selectedSlot()) {
            inventory.equip(*found, true);
        }
    }

    void queue(ModuleContext &context, const BlockPos &target, int64_t tick) {
        holdBestTool(context, target);
        breaking_ = std::make_shared<bool>(true);
        auto flag = breaking_;
        context.interactor().breakBlock(target, [flag](InteractionResult) {
            *flag = false;
        });
        target_ = target;
        waitUntil_ = 0;
        nextSwing_ = tick + kSwingIntervalTicks;
        swing(context);
    }

    void drop(ModuleContext &context) {
        if (!target_) {
            return;
        }
        if (*breaking_) {
            context.interactor().cancel();
        }
        target_.reset();
        breaking_ = std::make_shared<bool>(false);
        waitUntil_ = 0;
        nextSwing_ = 0;
    }

    static void swing(ModuleContext &context) {
        AnimatePacket animation;
        animation.mAction = AnimatePacket::Action::SwingArm;
        animation.mRuntimeActorId = context.world().player().runtimeId;
        animation.mData = 0.0f;
        animation.mSwingSource = kMineSwing;
        context.sendToPlayer(animation);
    }

    static bool collides(ModuleContext &context, const std::array<double, 3> &eye) {
        constexpr double kEpsilon = 1e-4;
        const double feet = eye[1] - kEyeHeight;
        const int minX = static_cast<int>(std::floor(eye[0] - kHalfWidth + kEpsilon));
        const int maxX = static_cast<int>(std::floor(eye[0] + kHalfWidth - kEpsilon));
        const int minY = static_cast<int>(std::floor(feet + kEpsilon));
        const int maxY = static_cast<int>(std::floor(feet + kHeight - kEpsilon));
        const int minZ = static_cast<int>(std::floor(eye[2] - kHalfWidth + kEpsilon));
        const int maxZ = static_cast<int>(std::floor(eye[2] + kHalfWidth - kEpsilon));
        for (int x = minX; x <= maxX; ++x) {
            for (int y = minY; y <= maxY; ++y) {
                for (int z = minZ; z <= maxZ; ++z) {
                    const auto name = blockNameAt(context.blocks(), x, y, z);
                    if (!name || solid(context, {x, y, z}, *name)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool walk(ModuleContext &context, PlayerAuthInputPacket &input) {
        if (!walkForward_.value() || hasFlag(input, PlayerAuthInputData::HandleTeleport)) {
            return false;
        }
        const bool freeCam = context.automation().freeCam.active;
        if (!freeCam) {
            if (input.mMotionX * input.mMotionX + input.mMotionY * input.mMotionY > 0.0001f) {
                return false;
            }
            for (const auto flag : kStanceTransitions) {
                if (hasFlag(input, flag)) {
                    return false;
                }
            }
        }
        const auto view = bodyView(context, input);
        double speed = 0.24;
        if (hasFlag(input, PlayerAuthInputData::Sprinting)) {
            speed = 0.34;
        }
        if (hasFlag(input, PlayerAuthInputData::Sneaking)) {
            speed = 0.12;
        }
        if (!context.world().player().onGround && speed > 0.3) {
            speed = 0.3;
        }
        const auto forward = direction(std::round(view.yaw), 0.0);
        const std::array<double, 3> next{view.eye[0] + forward[0] * 0.5 * speed, view.eye[1] + forward[1] * 0.5 * speed,
                                         view.eye[2] + forward[2] * 0.5 * speed};
        if (collides(context, next)) {
            return false;
        }
        if (freeCam) {
            auto &body = context.automation().freeCam;
            body.moveRequested = true;
            body.move = {static_cast<float>(next[0]), static_cast<float>(next[1]), static_cast<float>(next[2])};
            return false;
        }
        const float deltaY = input.mDelta.y;
        const double x = next[0] - view.eye[0];
        const double z = next[2] - view.eye[2];
        const double length = std::hypot(x, z);
        float strafe = 0.0f;
        float forwardMove = 0.0f;
        if (length != 0.0) {
            const double radians = view.yaw * kPi / 180.0;
            forwardMove = static_cast<float>((-x * std::sin(radians) + z * std::cos(radians)) / length);
            strafe = static_cast<float>((x * std::cos(radians) + z * std::sin(radians)) / length);
        }
        input.mMotionX = strafe;
        input.mMotionY = forwardMove;
        input.mAnalogMoveVectorX = strafe;
        input.mAnalogMoveVectorY = forwardMove;
        input.mRawMoveVectorX = strafe;
        input.mRawMoveVectorY = forwardMove;
        input.mDelta = {static_cast<float>(x), deltaY, static_cast<float>(z)};
        input.mPosition = {static_cast<float>(next[0]), static_cast<float>(next[1]), static_cast<float>(next[2])};
        SetActorMotionPacket motion;
        motion.mRuntimeActorId = context.world().player().runtimeId;
        motion.mMotion = {input.mDelta.x, 0.0f, input.mDelta.z};
        motion.mTick = static_cast<uint64_t>(input.mTick);
        context.sendToPlayer(motion);
        return true;
    }

    DecimalSetting &range_;
    ToggleSetting &walkForward_;
    ToggleSetting &autoTool_;
    ToggleSetting &safe_;
    ChoiceSetting &blocks_;
    std::optional<BlockPos> target_;
    std::shared_ptr<bool> breaking_ = std::make_shared<bool>(false);
    int64_t waitUntil_ = 0;
    int64_t nextSwing_ = 0;
};

SOLAR_MODULE(AutoDig);

}
}
