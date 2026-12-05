#include "solar/core/ChatStyle.h"
#include "solar/game/render/Shape.h"
#include "solar/game/world/Abilities.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/MovementConstants.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"
#include "Protocol/Packets/UpdateAbilitiesPacket.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace solar {
namespace {

constexpr int32_t kSpectator = 6;
constexpr int32_t kStanceSneaking = 0x001;
constexpr int32_t kStanceSprinting = 0x002;
constexpr int32_t kStanceSwimming = 0x004;
constexpr int32_t kStanceGliding = 0x008;
constexpr int32_t kStanceFlying = 0x010;
constexpr int32_t kStanceCrawling = 0x100;
constexpr int32_t kStanceSpinAttack = 0x200;
constexpr double kStepMaxRise = 0.3332;
constexpr double kStepMinDrop = -0.65;
constexpr double kStepMaxHorizontal = 0.1156;
constexpr double kPi = 3.14159265358979323846;
constexpr float kOriginRenderDistance = 128.0f;
constexpr float kHighlightHeight = 0.72f;
constexpr float kHighlightScale = 1.15f;
const uint32_t kOriginColor = argb(255, 24, 24);
const uint32_t kOriginBackground = argb(255, 24, 24, 90);
const std::string kHighlightGlyph = "\xC2\xA7"
                                    "c██\n██\n██";

struct StanceTransition {
    int32_t mask;
    PlayerAuthInputData start;
    PlayerAuthInputData stop;
};

constexpr std::array<StanceTransition, 7> kTransitions = {{
    {kStanceSneaking, PlayerAuthInputData::StartSneaking, PlayerAuthInputData::StopSneaking},
    {kStanceSwimming, PlayerAuthInputData::StartSwimming, PlayerAuthInputData::StopSwimming},
    {kStanceGliding, PlayerAuthInputData::StartGliding, PlayerAuthInputData::StopGliding},
    {kStanceCrawling, PlayerAuthInputData::StartCrawling, PlayerAuthInputData::StopCrawling},
    {kStanceSpinAttack, PlayerAuthInputData::StartSpinAttack, PlayerAuthInputData::StopSpinAttack},
    {kStanceSprinting, PlayerAuthInputData::StartSprinting, PlayerAuthInputData::StopSprinting},
    {kStanceFlying, PlayerAuthInputData::StartFlying, PlayerAuthInputData::StopFlying},
}};

constexpr std::array<PlayerAuthInputData, 14> kUnsetFlags = {
    PlayerAuthInputData::Sneaking,         PlayerAuthInputData::Sprinting,       PlayerAuthInputData::SneakDown,
    PlayerAuthInputData::SprintDown,       PlayerAuthInputData::SneakToggleDown, PlayerAuthInputData::PersistSneak,
    PlayerAuthInputData::SneakReleasedRaw, PlayerAuthInputData::SneakPressedRaw, PlayerAuthInputData::SneakCurrentRaw,
    PlayerAuthInputData::Jumping,          PlayerAuthInputData::StartJumping,    PlayerAuthInputData::JumpReleasedRaw,
    PlayerAuthInputData::JumpPressedRaw,   PlayerAuthInputData::JumpCurrentRaw};

bool hasFlag(const std::vector<int32_t> &flags, PlayerAuthInputData flag) {
    return std::find(flags.begin(), flags.end(), static_cast<int32_t>(flag)) != flags.end();
}

int32_t stanceOf(const std::vector<int32_t> &flags) {
    int32_t stance = 0;
    if (hasFlag(flags, PlayerAuthInputData::Sneaking) || hasFlag(flags, PlayerAuthInputData::SneakDown)) {
        stance |= kStanceSneaking;
    }
    if (hasFlag(flags, PlayerAuthInputData::Sprinting) || hasFlag(flags, PlayerAuthInputData::SprintDown)) {
        stance |= kStanceSprinting;
    }
    if (hasFlag(flags, PlayerAuthInputData::StartSwimming)) {
        stance |= kStanceSwimming;
    }
    if (hasFlag(flags, PlayerAuthInputData::StartGliding)) {
        stance |= kStanceGliding;
    }
    if (hasFlag(flags, PlayerAuthInputData::StartFlying)) {
        stance |= kStanceFlying;
    }
    if (hasFlag(flags, PlayerAuthInputData::StartCrawling)) {
        stance |= kStanceCrawling;
    }
    if (hasFlag(flags, PlayerAuthInputData::StartSpinAttack)) {
        stance |= kStanceSpinAttack;
    }
    return stance;
}

bool locomotion(const Vector3f &from, const Vector3f &to) {
    const double rise = to.y - from.y;
    if (rise > kStepMaxRise || rise < kStepMinDrop) {
        return false;
    }
    const double x = to.x - from.x;
    const double z = to.z - from.z;
    return x * x + z * z <= kStepMaxHorizontal;
}

Uuid randomUuid() {
    static thread_local std::mt19937_64 generator{std::random_device{}()};
    uint64_t most = generator();
    uint64_t least = generator();
    most = (most & ~0xF000ULL) | 0x4000ULL;
    least = (least & ~(0xC000000000000000ULL)) | 0x8000000000000000ULL;
    return {most, least};
}

class FreeCam final : public Module {
public:
    FreeCam()
        : Module({"free_cam", "FreeCam", ModuleCategory::Visual, "Detaches your camera from your body."}),
          horizontal_(decimal("horizontal", "Horizontal Speed", 1.0, 0.1, 5.0, 0.1)),
          vertical_(decimal("vertical", "Vertical Speed", 1.0, 0.1, 2.0, 0.1)) {
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            event.context().automation().camera.acquire(event.context(), CameraOwner::FreeCam);
            viewPosition_ = packet.mPosition;
            auto &body = event.context().automation().freeCam;
            if (body.moveRequested) {
                body.moveRequested = false;
                moveBody(event.context(), {body.move[0], body.move[1], body.move[2]});
            }
            sanitize(packet);
            event.markModified();
        });
        onServerPacket<MovePlayerPacket>([this](MovePlayerPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (static_cast<uint64_t>(packet.mRuntimeActorId) != context.world().player().runtimeId) {
                return;
            }
            moveBody(context, packet.mPosition);
            event.cancel();
        });
        onServerPacket<UpdateAbilitiesPacket>([](UpdateAbilitiesPacket &packet, PacketEvent &event) {
            applyAbilityOverrides(event.context(), packet.mAbilities);
            event.markModified();
        });
        onServerPacket<SetActorMotionPacket>([](SetActorMotionPacket &packet, PacketEvent &event) {
            if (packet.mRuntimeActorId == event.context().world().player().runtimeId) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        context.automation().camera.acquire(context, CameraOwner::FreeCam);
        const auto &player = context.world().player();
        origin_ = player.position;
        body_ = player.position;
        viewPosition_ = player.position;
        yaw_ = player.yaw;
        pitch_ = player.pitch;
        headYaw_ = player.headYaw;
        pendingStance_ = stanceOf(player.inputFlags);
        savedGameMode_ = player.gameMode;
        auto &body = context.automation().freeCam;
        body = FreeCamBody{};
        body.active = true;
        body.origin = {origin_.x, origin_.y, origin_.z};
        body.yaw = yaw_;
        body.pitch = pitch_;
        sendGameType(context, kSpectator);
        spawnBody(context);
        updateAbilities(context);
    }

    void onDisable(ModuleContext &context) override {
        context.automation().freeCam = FreeCamBody{};
        sendGameType(context, savedGameMode_);
        updateAbilities(context);
        const auto &player = context.world().player();
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(player.runtimeId);
        move.mPosition = origin_;
        move.mRotation = {player.pitch, player.yaw, player.headYaw};
        move.mMode = MovePlayerMode::Teleport;
        move.mOnGround = player.onGround;
        move.mTick = player.tick;
        context.sendToPlayer(move);
        removeBody(context);
        context.automation().camera.release(context, CameraOwner::FreeCam);
    }

    void onSettingsChanged(ModuleContext &context) override {
        updateAbilities(context);
    }

    void onDraw(ModuleContext &, ShapeCanvas &canvas) override {
        const float x = origin_.x - viewPosition_.x;
        const float z = origin_.z - viewPosition_.z;
        if (x * x + z * z > kOriginRenderDistance * kOriginRenderDistance) {
            return;
        }
        const Vector3f feet{origin_.x, origin_.y - kPlayerEyeHeight, origin_.z};
        const float half = kDefaultEntityWidth / 2.0f;
        canvas.box("freecam_origin_esp", {feet.x - half, feet.y, feet.z - half},
                   {kDefaultEntityWidth, kDefaultEntityHeight, kDefaultEntityWidth}, kOriginColor);
        auto &highlight = canvas.text("freecam_origin_highlight", {feet.x, feet.y + kHighlightHeight, feet.z},
                                      kHighlightGlyph, kOriginColor);
        highlight.scale = kHighlightScale;
        highlight.background = kOriginBackground;
    }

private:
    static void sendGameType(ModuleContext &context, int32_t gameMode) {
        SetPlayerGameTypePacket packet;
        packet.mGamemode = gameMode;
        context.sendToPlayer(packet);
    }

    void spawnBody(ModuleContext &context) {
        const auto &world = context.world();
        const auto &entry = world.selfListEntry();
        if (!entry) {
            return;
        }
        const uint64_t self = world.player().runtimeId;
        uint64_t runtimeId = (uint64_t{1} << 46) | (self & 0xffffff);
        while (runtimeId == self || world.entity(runtimeId) != nullptr) {
            ++runtimeId;
        }
        cloneRuntimeId_ = runtimeId;
        cloneUniqueId_ = static_cast<int64_t>(runtimeId);
        cloneUuid_ = randomUuid();
        const auto &name = world.player().name;

        auto clone = *entry;
        clone.mUuid = cloneUuid_;
        clone.mActorId = cloneUniqueId_;
        clone.mName = name;
        PlayerListPacket add;
        add.mEntries.push_back(clone);
        context.sendToPlayer(add);

        AddPlayerPacket player;
        player.mUuid = cloneUuid_;
        player.mUsername = name;
        player.mRuntimeActorId = static_cast<int64_t>(cloneRuntimeId_);
        player.mPosition = origin_;
        player.mRotation = {pitch_, yaw_, headYaw_};
        player.mHand = context.inventory().heldItem();
        player.mGameType = savedGameMode_;
        player.mAbilities.mUniqueActorId = cloneUniqueId_;
        player.mAbilities.mPlayerPermission = 1;
        player.mBuildPlatform = entry->mBuildPlatform;
        context.sendToPlayer(player);

        PlayerListPacket::Entry removal(cloneUuid_);
        removal.mAction = PlayerListPacket::Action::Remove;
        PlayerListPacket remove;
        remove.mEntries.push_back(removal);
        context.sendToPlayer(remove);
    }

    void removeBody(ModuleContext &context) {
        if (cloneUniqueId_ == 0) {
            return;
        }
        RemoveActorPacket remove;
        remove.mUniqueActorId = cloneUniqueId_;
        context.sendToPlayer(remove);
        PlayerListPacket::Entry removal(cloneUuid_);
        removal.mAction = PlayerListPacket::Action::Remove;
        PlayerListPacket list;
        list.mEntries.push_back(removal);
        context.sendToPlayer(list);
        cloneRuntimeId_ = 0;
        cloneUniqueId_ = 0;
        cloneUuid_ = {};
    }

    void moveBody(ModuleContext &context, const Vector3f &position) {
        origin_ = position;
        context.automation().freeCam.origin = {position.x, position.y, position.z};
        if (cloneRuntimeId_ == 0) {
            return;
        }
        MovePlayerPacket move;
        move.mRuntimeActorId = static_cast<int64_t>(cloneRuntimeId_);
        move.mPosition = position;
        move.mRotation = {pitch_, yaw_, headYaw_};
        move.mMode = MovePlayerMode::Normal;
        context.sendToPlayer(move);
    }

    void sanitize(PlayerAuthInputPacket &packet) {
        const Vector3f previous = body_;
        body_ = origin_;
        const int32_t stance = std::exchange(pendingStance_, 0);
        packet.mPosition = origin_;
        packet.mRotation = {pitch_, yaw_, headYaw_};
        packet.mInteractRotationX = pitch_;
        packet.mInteractRotationY = yaw_;
        for (const auto flag : kUnsetFlags) {
            removeInputFlag(packet, flag);
        }
        for (const auto &transition : kTransitions) {
            removeInputFlag(packet, transition.start);
            removeInputFlag(packet, transition.stop);
            if ((stance & transition.mask) != 0) {
                addInputFlag(packet, transition.stop);
            }
        }
        if (locomotion(previous, origin_)) {
            const double x = origin_.x - previous.x;
            const double z = origin_.z - previous.z;
            const double length = std::hypot(x, z);
            float strafe = 0.0f;
            float forward = 0.0f;
            if (length != 0.0) {
                const double radians = yaw_ * kPi / 180.0;
                forward = static_cast<float>((-x * std::sin(radians) + z * std::cos(radians)) / length);
                strafe = static_cast<float>((x * std::cos(radians) + z * std::sin(radians)) / length);
            }
            setMove(packet, strafe, forward);
            packet.mDelta = {origin_.x - previous.x, origin_.y - previous.y, origin_.z - previous.z};
            return;
        }
        setMove(packet, 0.0f, 0.0f);
        packet.mDelta = {0.0f, 0.0f, 0.0f};
    }

    static void setMove(PlayerAuthInputPacket &packet, float x, float y) {
        packet.mMotionX = x;
        packet.mMotionY = y;
        packet.mAnalogMoveVectorX = x;
        packet.mAnalogMoveVectorY = y;
        packet.mRawMoveVectorX = x;
        packet.mRawMoveVectorY = y;
    }

    DecimalSetting &horizontal_;
    DecimalSetting &vertical_;
    Vector3f origin_;
    Vector3f body_;
    Vector3f viewPosition_;
    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    float headYaw_ = 0.0f;
    int32_t pendingStance_ = 0;
    int32_t savedGameMode_ = 0;
    uint64_t cloneRuntimeId_ = 0;
    int64_t cloneUniqueId_ = 0;
    Uuid cloneUuid_;
};

SOLAR_MODULE(FreeCam);

}
}
