#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kGravity = 0.08f;
constexpr float kDrag = 0.98f;
constexpr float kHorizontalDrag = 0.98f;
constexpr float kReach = 6.0f;
constexpr int kPredictionTicks = 40;
constexpr int kPlanLifetimeTicks = 24;
constexpr int kBlockConfirmTicks = 5;
const std::string kLadder = "minecraft:ladder";

int floorBlock(float value) {
    return static_cast<int>(std::floor(value));
}

bool solidSupport(const BlockLookup &block) {
    return block.found() && !passableBlock(block.state->name) && !liquidBlock(block.state->name) &&
           block.state->name != kLadder;
}

bool unstableSupportName(const std::string &name) {
    for (const auto *part : {"sand", "gravel", "concrete_powder", "anvil", "dragon_egg", "scaffolding",
                             "fire", "magma", "cactus", "powder_snow", "tnt"}) {
        if (name.find(part) != std::string::npos) return true;
    }
    return false;
}

bool stableSupport(const BlockLookup &block) {
    return solidSupport(block) && !unstableSupportName(block.state->name);
}

bool ladderBlock(const BlockLookup &block) {
    return block.found() && block.state->name == kLadder;
}

bool stableSupportItem(const ItemStack &item, const BlockWorld &blocks, bool avoidObsidian) {
    if (!usableBlockItem(item)) return false;
    const auto name = itemIdentifier(item);
    if (name == kLadder || liquidBlock(name) || passableBlock(name)) return false;
    if (avoidObsidian && name.find("obsidian") != std::string::npos) return false;
    if (unstableSupportName(name)) return false;
    const auto *state = blocks.palette().state(static_cast<uint32_t>(item.mBlockDefinition->getRuntimeId()));
    return state != nullptr && state->name == name && stableSupport({BlockLookupResult::Found, 0, state});
}

int supportPreference(const ItemStack &item) {
    const auto &name = itemIdentifier(item);
    if (name.find("stone") != std::string::npos || name.find("brick") != std::string::npos ||
        name.find("deepslate") != std::string::npos || name.find("blackstone") != std::string::npos) return 0;
    if (name.find("planks") != std::string::npos || name.find("dirt") != std::string::npos) return 1;
    return 2;
}

float squaredDistance(float x1, float z1, float x2, float z2) {
    const float dx = x1 - x2;
    const float dz = z1 - z2;
    return dx * dx + dz * dz;
}

struct FallPoint {
    float x = 0.0f;
    float feetY = 0.0f;
    float z = 0.0f;
    int tick = 0;
};

struct FallPrediction {
    std::array<FallPoint, kPredictionTicks + 1> points{};
    size_t count = 0;
    float drop = 0.0f;
    BlockPos landing{};
};

std::optional<FallPrediction> predictFall(const BlockWorld &blocks, const PlayerAuthInputPacket &input) {
    FallPrediction result;
    float x = input.mPosition.x;
    float feetY = input.mPosition.y - kPlayerEyeHeight;
    float z = input.mPosition.z;
    const float startY = feetY;
    float vx = input.mDelta.x;
    float vy = input.mDelta.y;
    float vz = input.mDelta.z;

    result.points[result.count++] = {x, feetY, z, 0};
    for (int tick = 1; tick <= kPredictionTicks; ++tick) {
        vy = (vy - kGravity) * kDrag;
        const float nextX = x + vx;
        const float nextY = feetY + vy;
        const float nextZ = z + vz;
        vx *= kHorizontalDrag;
        vz *= kHorizontalDrag;

        const float distance = std::sqrt((nextX - x) * (nextX - x) + (nextY - feetY) * (nextY - feetY) +
                                         (nextZ - z) * (nextZ - z));
        const int samples = std::max(1, static_cast<int>(std::ceil(distance / 0.2f)));
        for (int sample = 1; sample <= samples; ++sample) {
            const float t = static_cast<float>(sample) / samples;
            const FallPoint point{x + (nextX - x) * t, feetY + (nextY - feetY) * t,
                                  z + (nextZ - z) * t, tick};
            const BlockPos floor{floorBlock(point.x), floorBlock(point.feetY - 0.03f), floorBlock(point.z)};
            const auto below = blocks.blockAt(floor.x, floor.y - 1, floor.z);
            if (!below.found()) {
                return std::nullopt;
            }
            if (solidSupport(below)) {
                result.drop = std::max(0.0f, startY - static_cast<float>(floor.y));
                result.landing = {floor.x, floor.y - 1, floor.z};
                return result;
            }
        }
        x = nextX;
        feetY = nextY;
        z = nextZ;
        if (result.count < result.points.size()) {
            result.points[result.count++] = {x, feetY, z, tick};
        }
    }
    return std::nullopt;
}

struct LadderPlan {
    BlockPos ladder{};
    BlockPos support{};
    BlockSupport anchor{};
    int supportFace = -1;
    bool buildSupport = false;
    bool existing = false;
    float catchX = 0.0f;
    float catchZ = 0.0f;
    int catchTick = 0;
    float score = 0.0f;
};

std::optional<BlockSupport> horizontalSupport(const BlockWorld &blocks, const BlockPos &ladder, int face) {
    const auto position = faceOffset(ladder, face);
    const auto lookup = blocks.blockAt(position.x, position.y, position.z);
    if (!stableSupport(lookup)) {
        return std::nullopt;
    }
    BlockSupport support;
    support.position = position;
    support.face = oppositeFace(face);
    support.state = lookup.state;
    support.networkId = lookup.networkId;
    switch (support.face) {
    case 2: support.clicked = {0.5f, 0.5f, 0.0f}; break;
    case 3: support.clicked = {0.5f, 0.5f, 1.0f}; break;
    case 4: support.clicked = {0.0f, 0.5f, 0.5f}; break;
    default: support.clicked = {1.0f, 0.5f, 0.5f}; break;
    }
    return support;
}

class AutoLadder final : public Module {
public:
    AutoLadder()
        : Module({"auto_ladder", "AutoLadder", ModuleCategory::Player,
                  "Catches dangerous falls with an existing or automatically placed ladder."}),
          lethal_(toggle("lethal", "On Lethal Fall", true)),
          heightTrigger_(toggle("height_trigger", "On Fall Height", false)),
          threshold_(decimal("threshold", "Fall Height (blocks)", 6.0, 3.0, 20.0, 1.0)),
          silentAim_(toggle("silent_aim", "Silent Aim", false)),
          buildSupport_(toggle("build_support", "Place Support Block", true)),
          blacklist_(toggle("blacklist", "Avoid Obsidian Support", true)),
          heldSupportOnly_(toggle("held_support_only", "Use Held Support Block Only", false)),
          returnSlot_(toggle("return_slot", "Return To Previous Slot", true)),
          resetAngle_(toggle("reset_angle", "Restore View Angle", true)),
          failDelay_(decimal("fail_delay", "Retry Delay (ms)", 100.0, 0.0, 1000.0, 50.0)) {
        lethal_.setHint("Rescue only when predicted fall damage would kill you.");
        heightTrigger_.setHint("Also rescue when the predicted fall is at least the configured height.");
        threshold_.setHint("Only used when On Fall Height is enabled.");
        silentAim_.setHint("Aim at placement targets in the interaction rotation without moving the visible view.");
        buildSupport_.setHint("Allow placing one stable support block before placing the ladder.");
        blacklist_.setHint("Skip obsidian in the hotbar when choosing an automatically selected support block.");
        heldSupportOnly_.setHint("Use the currently selected item as support; do not switch to another support block.");
        returnSlot_.setHint("Restore the hotbar slot selected when the rescue started.");
        resetAngle_.setHint("Restore the visible view on the next movement packet after a visible placement turn.");
        failDelay_.setHint("Wait this long before retrying after no valid plan or a rejected placement.");
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            update(event.context(), packet, event);
        });
    }

    void onEnable(ModuleContext &) override { reset(); }

    void onDisable(ModuleContext &context) override {
        restoreSlot(context);
        reset();
    }

    std::string arrayInfo() const override {
        return std::to_string(ladderCount_);
    }

private:
    enum class Phase { Idle, NeedSupport, WaitingSupport, NeedLadder, WaitingLadder, Catching };

    bool shouldRescue(const ModuleContext &context, float drop) const {
        const float fallDamage = std::max(0.0f, drop - 3.0f);
        const auto &player = context.world().player();
        const bool lethal = lethal_.value() && player.health > 0.0f && fallDamage >= player.health;
        const bool height = heightTrigger_.value() && drop >= threshold_.value();
        return lethal || height;
    }

    std::optional<int> ladderSlot(const Inventory &inventory) const {
        return inventory.findSlot(0, Inventory::kHotbarSize, [](const ItemStack &item) {
            return item.mCount > 0 && itemIdentifier(item) == kLadder;
        });
    }

    std::optional<int> supportSlot(ModuleContext &context) const {
        const auto &inventory = context.inventory();
        const auto allowed = [this, &context](const ItemStack &item) {
            return stableSupportItem(item, context.blocks(), blacklist_.value());
        };
        if (heldSupportOnly_.value()) {
            return allowed(inventory.heldItem()) ? std::optional<int>(inventory.selectedSlot()) : std::nullopt;
        }
        std::optional<int> best;
        int bestPreference = 99;
        for (int slot = 0; slot < Inventory::kHotbarSize; ++slot) {
            const auto &item = inventory.item({ContainerKind::Inventory, slot});
            if (!allowed(item)) continue;
            const int preference = supportPreference(item);
            if (preference < bestPreference) {
                best = slot;
                bestPreference = preference;
            }
        }
        return best;
    }

    std::optional<LadderPlan> findPlan(ModuleContext &context, const FallPrediction &fall) const {
        const auto &blocks = context.blocks();
        const auto &player = context.world().player();
        const float originX = player.position.x;
        const float originZ = player.position.z;
        std::optional<LadderPlan> best;

        for (size_t index = 1; index < fall.count; ++index) {
            const auto &point = fall.points[index];
            for (int dy = -1; dy <= 0; ++dy) {
                const int y = floorBlock(point.feetY) + dy;
                for (int dx = -1; dx <= 1; ++dx) {
                    for (int dz = -1; dz <= 1; ++dz) {
                        const BlockPos cell{floorBlock(point.x) + dx, y, floorBlock(point.z) + dz};
                        if (!ladderBlock(blocks.blockAt(cell.x, cell.y, cell.z))) continue;
                        const float cx = cell.x + 0.5f;
                        const float cz = cell.z + 0.5f;
                        const float correction = std::sqrt(squaredDistance(point.x, point.z, cx, cz));
                        if (correction > 1.25f) continue;
                        LadderPlan candidate;
                        candidate.ladder = cell;
                        candidate.existing = true;
                        candidate.catchX = cx;
                        candidate.catchZ = cz;
                        candidate.catchTick = point.tick;
                        candidate.score = point.tick + correction * 5.0f +
                                          std::sqrt(squaredDistance(originX, originZ, cx, cz));
                        if (!best || candidate.score < best->score) best = candidate;
                    }
                }
            }
        }
        if (best) return best;

        if (!ladderSlot(context.inventory())) return std::nullopt;
        const bool canBuild = buildSupport_.value() && supportSlot(context).has_value();
        const auto eye = player.position;
        constexpr std::array<int, 4> horizontalFaces{2, 3, 4, 5};
        for (size_t index = 1; index < fall.count; ++index) {
            const auto &point = fall.points[index];
            if (point.tick < 4) continue;
            const int baseY = floorBlock(point.feetY);
            for (int yOffset = 0; yOffset <= 1; ++yOffset) {
                const int y = baseY + yOffset;
                for (int dx = -1; dx <= 1; ++dx) {
                    for (int dz = -1; dz <= 1; ++dz) {
                        const BlockPos cell{floorBlock(point.x) + dx, y, floorBlock(point.z) + dz};
                        if (!replaceableBlock(blocks, cell)) continue;
                        const float cx = cell.x + 0.5f;
                        const float cz = cell.z + 0.5f;
                        const float correction = std::sqrt(squaredDistance(point.x, point.z, cx, cz));
                        if (correction > 1.1f) continue;
                        for (int face : horizontalFaces) {
                            LadderPlan candidate;
                            candidate.ladder = cell;
                            candidate.catchX = cx;
                            candidate.catchZ = cz;
                            candidate.catchTick = point.tick;
                            const auto direct = horizontalSupport(blocks, cell, face);
                            if (direct) {
                                candidate.support = direct->position;
                                candidate.anchor = *direct;
                                candidate.supportFace = face;
                            } else {
                                if (!canBuild) continue;
                                if (point.tick < 8) continue;
                                const auto supportCell = faceOffset(cell, face);
                                if (!replaceableBlock(blocks, supportCell) ||
                                    blockOccupied(context, supportCell.x, supportCell.y, supportCell.z)) continue;
                                const auto anchor = findSupport(blocks, supportCell, [](const BlockSupport &value) {
                                    return stableSupport({BlockLookupResult::Found, value.networkId, value.state});
                                });
                                if (!anchor) continue;
                                const float ax = anchor->position.x + 0.5f;
                                const float ay = anchor->position.y + 0.5f;
                                const float az = anchor->position.z + 0.5f;
                                const float reach = std::sqrt((ax - eye.x) * (ax - eye.x) +
                                                              (ay - eye.y) * (ay - eye.y) +
                                                              (az - eye.z) * (az - eye.z));
                                if (reach > kReach) continue;
                                candidate.buildSupport = true;
                                candidate.support = supportCell;
                                candidate.anchor = *anchor;
                                candidate.supportFace = face;
                            }
                            const float reach = std::sqrt(
                                (candidate.anchor.point().x - eye.x) * (candidate.anchor.point().x - eye.x) +
                                (candidate.anchor.point().y - eye.y) * (candidate.anchor.point().y - eye.y) +
                                (candidate.anchor.point().z - eye.z) * (candidate.anchor.point().z - eye.z));
                            if (reach > kReach) continue;
                            candidate.score = point.tick * 2.0f + correction * 8.0f + reach * 0.25f +
                                              std::sqrt(squaredDistance(originX, originZ, cx, cz));
                            if (!best || candidate.score < best->score) best = candidate;
                        }
                    }
                }
            }
        }
        return best;
    }

    void update(ModuleContext &context, PlayerAuthInputPacket &input, PacketEvent &event) {
        ladderCount_ = context.inventory().count(kLadder);
        if (viewRestorePending_) {
            input.mRotation = {savedPitch_, savedYaw_, savedYaw_};
            viewRestorePending_ = false;
            event.markModified();
        }
        const auto &player = context.world().player();
        if (ridingVehicle(input) || player.gliding || player.onGround || input.mDelta.y >= 0.0f) {
            if (phase_ != Phase::Idle && (player.onGround || input.mDelta.y >= 0.0f)) finish(context);
            return;
        }

        if (phase_ == Phase::Idle) {
            if (Clock::now() < retryAfter_) return;
            const auto fall = predictFall(context.blocks(), input);
            if (!fall || !shouldRescue(context, fall->drop)) return;
            const auto candidate = findPlan(context, *fall);
            if (!candidate) {
                retryAfter_ = Clock::now() + std::chrono::milliseconds(
                    static_cast<int>(std::max(failDelay_.value(), 0.0)));
                return;
            }
            plan_ = *candidate;
            phase_ = candidate->existing ? Phase::Catching
                                        : (candidate->buildSupport ? Phase::NeedSupport : Phase::NeedLadder);
            elapsed_ = 0;
            originalSlot_ = context.inventory().selectedSlot();
            savedPitch_ = input.mRotation.x;
            savedYaw_ = input.mRotation.y;
        }

        if (!plan_) return;
        ++elapsed_;
        if (elapsed_ > kPlanLifetimeTicks) {
            retryAfter_ = Clock::now() + std::chrono::milliseconds(
                static_cast<int>(std::max(failDelay_.value(), 0.0)));
            finish(context);
            return;
        }

        if (phase_ == Phase::WaitingSupport) {
            const auto placed = context.blocks().blockAt(plan_->support.x, plan_->support.y, plan_->support.z);
            if (stableSupport(placed)) {
                phase_ = Phase::NeedLadder;
                confirmTicks_ = 0;
            } else if (++confirmTicks_ > kBlockConfirmTicks) {
                retryAfter_ = Clock::now() + std::chrono::milliseconds(
                    static_cast<int>(std::max(failDelay_.value(), 0.0)));
                finish(context);
                return;
            }
        }
        if (phase_ == Phase::WaitingLadder) {
            if (ladderBlock(context.blocks().blockAt(plan_->ladder.x, plan_->ladder.y, plan_->ladder.z))) {
                phase_ = Phase::Catching;
                confirmTicks_ = 0;
            } else if (++confirmTicks_ > kBlockConfirmTicks) {
                retryAfter_ = Clock::now() + std::chrono::milliseconds(
                    static_cast<int>(std::max(failDelay_.value(), 0.0)));
                finish(context);
                return;
            }
        }

        steer(input, plan_->catchX, plan_->catchZ);
        if (phase_ == Phase::NeedSupport) {
            if (place(context, input, event, plan_->anchor, true)) {
                phase_ = Phase::WaitingSupport;
                confirmTicks_ = 0;
            }
        } else if (phase_ == Phase::NeedLadder) {
            const auto support = plan_->buildSupport
                                     ? supportForPlacedBlock(context.blocks(), plan_->support, plan_->supportFace)
                                     : std::optional<BlockSupport>(plan_->anchor);
            if (support && place(context, input, event, *support, false)) {
                phase_ = Phase::WaitingLadder;
                confirmTicks_ = 0;
            }
        }

        event.markModified();

        const float feetY = input.mPosition.y - kPlayerEyeHeight;
        if (std::sqrt(squaredDistance(input.mPosition.x, input.mPosition.z, plan_->catchX, plan_->catchZ)) < 0.32f &&
            feetY >= plan_->ladder.y - 0.15f && feetY <= plan_->ladder.y + 1.15f) {
            finish(context);
        }
    }

    static std::optional<BlockSupport> supportForPlacedBlock(const BlockWorld &blocks, const BlockPos &position,
                                                             int face) {
        const auto lookup = blocks.blockAt(position.x, position.y, position.z);
        if (!stableSupport(lookup)) return std::nullopt;
        BlockSupport support;
        support.position = position;
        support.face = oppositeFace(face);
        support.state = lookup.state;
        support.networkId = lookup.networkId;
        switch (support.face) {
        case 2: support.clicked = {0.5f, 0.5f, 0.0f}; break;
        case 3: support.clicked = {0.5f, 0.5f, 1.0f}; break;
        case 4: support.clicked = {0.0f, 0.5f, 0.5f}; break;
        default: support.clicked = {1.0f, 0.5f, 0.5f}; break;
        }
        return support;
    }

    bool place(ModuleContext &context, PlayerAuthInputPacket &input, PacketEvent &event,
               const BlockSupport &support, bool scaffoldBlock) {
        auto &inventory = context.inventory();
        const auto slot = scaffoldBlock ? supportSlot(context) : ladderSlot(inventory);
        if (!slot || *slot != inventory.selectedSlot()) {
            if (slot) inventory.select(*slot);
            return false;
        }
        if (input.mHasItemUseTransaction) return false;

        const auto &held = inventory.item({ContainerKind::Inventory, *slot});
        const auto aim = support.aim();
        const MotionVector eye{input.mPosition.x, input.mPosition.y, input.mPosition.z};
        const auto point = support.point();
        if (silentAim_.value()) {
            PlayerAuthInputPacket aimed = input;
            faceTowards(aimed, eye, {point.x, point.y, point.z});
            input.mInteractRotationX = aimed.mInteractRotationX;
            input.mInteractRotationY = aimed.mInteractRotationY;
        } else {
            savedPitch_ = input.mRotation.x;
            savedYaw_ = input.mRotation.y;
            faceTowards(input, eye, {point.x, point.y, point.z});
            viewRestorePending_ = resetAngle_.value();
        }
        const BlockLookup clicked{BlockLookupResult::Found, support.networkId, support.state};
        writeBlockUse(input, BlockUseKind::ClickBlock, aim, *slot, held, clicked);
        event.markModified();
        return true;
    }

    static void clearDirectionFlags(PlayerAuthInputPacket &input) {
        for (const auto flag : {PlayerAuthInputData::Up, PlayerAuthInputData::Down, PlayerAuthInputData::Left,
                                PlayerAuthInputData::Right, PlayerAuthInputData::UpLeft, PlayerAuthInputData::UpRight,
                                PlayerAuthInputData::DownLeft, PlayerAuthInputData::DownRight}) {
            removeInputFlag(input, flag);
        }
    }

    static void steer(PlayerAuthInputPacket &input, float targetX, float targetZ) {
        const float dx = targetX - input.mPosition.x;
        const float dz = targetZ - input.mPosition.z;
        const float length = std::hypot(dx, dz);
        if (length < 0.18f) return;
        const float yaw = input.mRotation.y * 3.14159265358979323846f / 180.0f;
        const float forward = std::clamp((-dx * std::sin(yaw) + dz * std::cos(yaw)) / length, -1.0f, 1.0f);
        const float sideways = std::clamp((dx * std::cos(yaw) + dz * std::sin(yaw)) / length, -1.0f, 1.0f);
        input.mMotionX = sideways;
        input.mMotionY = forward;
        input.mAnalogMoveVectorX = input.mRawMoveVectorX = sideways;
        input.mAnalogMoveVectorY = input.mRawMoveVectorY = forward;
        clearDirectionFlags(input);
        const bool up = forward > 0.2f;
        const bool down = forward < -0.2f;
        const bool left = sideways > 0.2f;
        const bool right = sideways < -0.2f;
        if (up && left) addInputFlag(input, PlayerAuthInputData::UpLeft);
        else if (up && right) addInputFlag(input, PlayerAuthInputData::UpRight);
        else if (down && left) addInputFlag(input, PlayerAuthInputData::DownLeft);
        else if (down && right) addInputFlag(input, PlayerAuthInputData::DownRight);
        else if (up) addInputFlag(input, PlayerAuthInputData::Up);
        else if (down) addInputFlag(input, PlayerAuthInputData::Down);
        else if (left) addInputFlag(input, PlayerAuthInputData::Left);
        else if (right) addInputFlag(input, PlayerAuthInputData::Right);
    }

    void restoreSlot(ModuleContext &context) {
        if (originalSlot_ >= 0 && originalSlot_ < Inventory::kHotbarSize && returnSlot_.value() &&
            context.inventory().selectedSlot() != originalSlot_) {
            context.inventory().select(originalSlot_);
        }
        originalSlot_ = -1;
    }

    void finish(ModuleContext &context) {
        restoreSlot(context);
        plan_.reset();
        phase_ = Phase::Idle;
        elapsed_ = 0;
        confirmTicks_ = 0;
    }

    void reset() {
        plan_.reset();
        phase_ = Phase::Idle;
        elapsed_ = 0;
        confirmTicks_ = 0;
        originalSlot_ = -1;
        savedPitch_ = savedYaw_ = 0.0f;
        viewRestorePending_ = false;
    }

    ToggleSetting &lethal_;
    ToggleSetting &heightTrigger_;
    DecimalSetting &threshold_;
    ToggleSetting &silentAim_;
    ToggleSetting &buildSupport_;
    ToggleSetting &blacklist_;
    ToggleSetting &heldSupportOnly_;
    ToggleSetting &returnSlot_;
    ToggleSetting &resetAngle_;
    DecimalSetting &failDelay_;
    std::optional<LadderPlan> plan_;
    Phase phase_ = Phase::Idle;
    int elapsed_ = 0;
    int confirmTicks_ = 0;
    int originalSlot_ = -1;
    float savedPitch_ = 0.0f;
    float savedYaw_ = 0.0f;
    bool viewRestorePending_ = false;
    int ladderCount_ = 0;
    std::chrono::steady_clock::time_point retryAfter_{};
};

SOLAR_MODULE(AutoLadder);

}
}
