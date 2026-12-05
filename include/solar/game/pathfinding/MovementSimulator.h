#pragma once

#include "solar/game/pathfinding/BlockCollisions.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace solar {

struct MotionVector {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    MotionVector operator+(const MotionVector &other) const {
        return {x + other.x, y + other.y, z + other.z};
    }

    MotionVector operator-(const MotionVector &other) const {
        return {x - other.x, y - other.y, z - other.z};
    }

    MotionVector scaled(float factor) const {
        return {x * factor, y * factor, z * factor};
    }

    float lengthSquared() const {
        return x * x + y * y + z * z;
    }

    float horizontalLengthSquared() const {
        return x * x + z * z;
    }
};

struct MotionCell {
    const CollisionState *primary = nullptr;
    const CollisionState *extra = nullptr;
};

struct MotionInput {
    float sideways = 0.0f;
    float forward = 0.0f;
    bool jump = false;
    bool sneak = false;
    bool sprint = false;
    bool usingItem = false;
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool elytra = false;
    int32_t depthStrider = 0;
    int32_t soulSpeed = 0;
    int32_t swiftSneak = 0;
    int32_t riptide = 0;
    bool raining = false;
};

struct MotionTick {
    MotionVector position;
    MotionVector velocity;
    MotionVector movement;
    float moveSideways = 0.0f;
    float moveForward = 0.0f;
    MotionVector knockback;
    bool knockedBack = false;
    bool onGround = false;
    bool horizontalCollision = false;
    bool verticalCollision = false;
    bool startedJump = false;
    bool jumping = false;
    bool startGliding = false;
    bool stopGliding = false;
    bool startCrawling = false;
    bool stopCrawling = false;
    bool gliding = false;
    bool crawling = false;
    bool forcedSneak = false;
    bool startSpinAttack = false;
    bool stopSpinAttack = false;
    bool startSprinting = false;
    bool stopSprinting = false;
    bool startSneaking = false;
    bool stopSneaking = false;
    bool startFlying = false;
    bool stopFlying = false;
    bool startSwimming = false;
    bool stopSwimming = false;
    bool sneaking = false;
    bool sprinting = false;
    bool flying = false;
    bool swimming = false;
};

class MovementSimulator {
public:
    using CellLookup = std::function<MotionCell(int32_t x, int32_t y, int32_t z)>;

    MovementSimulator();

    void reset(const MotionVector &position);
    void teleport(const MotionVector &position);
    void knockback(const MotionVector &motion);

    void anchor(const MotionVector &position);
    void correct(const MotionVector &position, const MotionVector &motion, bool grounded);

    void hold();

    void keepPendingKnockback(const MovementSimulator &live);

    void takeSettings(const MovementSimulator &other);

    void setMovementSpeed(float current, float base);
    void setServerSprint(bool sprinting);
    void setGravity(bool affected);
    void setImmobile(bool value);
    void setScale(float value);
    void setAbilities(bool canFly, bool flying, bool clip, float horizontal, float vertical);
    void setGameType(int32_t value);
    void setEffects(int32_t jumpBoost, int32_t levitation, bool slow, bool weave);
    void setHunger(float value);

    MotionTick step(const MotionInput &input, const CellLookup &cells);

    const MotionVector &position() const {
        return feet_;
    }

    const MotionVector &currentVelocity() const {
        return velocity_;
    }

    bool grounded() const {
        return onGround_;
    }

    bool sneaking() const {
        return isSneaking_;
    }

    float speed() const {
        return movementSpeed_;
    }

    bool initialized() const {
        return ready_;
    }

    bool swimming() const {
        return isSwimming_;
    }

private:
    struct Fluid {
        bool water = false;
        bool lava = false;
        int bubbleDirection = 0;
        bool bubbleSurface = false;
    };

    struct CellHash {
        size_t operator()(const std::array<int32_t, 3> &key) const {
            size_t value = 0;
            for (int32_t component : key) {
                value ^= std::hash<int32_t>{}(component) + size_t(0x9e3779b9) + (value << 6) + (value >> 2);
            }
            return value;
        }
    };
    struct Scratch {
        struct CachedCell {
            std::array<int32_t, 3> key{};
            MotionCell value;
            bool valid = false;
        };
        std::array<CachedCell, 512> cells{};
        std::vector<CollisionBox> shapes;
        std::array<std::vector<std::array<int32_t, 3>>, 2> liquids;
        CollisionBox liquidBox{};
        bool liquidsValid = false;
        std::array<bool, 2> liquidKnown{};
        std::array<bool, 2> liquidPresent{};
    };

    struct Resolution {
        CollisionBox box;
        MotionVector movement;
        bool penetrated = false;
    };

    CollisionBox boundingBox() const;
    std::vector<CollisionBox> collisionBoxes(const CollisionBox &area) const;
    bool anyCollision(const CollisionBox &area) const;
    bool scanCollisions(const CollisionBox &area, std::vector<CollisionBox> *found) const;
    const CollisionState *cellState(int32_t x, int32_t y, int32_t z) const;
    MotionCell cell(int32_t x, int32_t y, int32_t z) const;
    const CollisionState *blockView(int32_t x, int32_t y, int32_t z) const;
    bool named(const CollisionState *state, std::string_view name) const;
    float friction(const CollisionState *state) const;
    bool climbable(int32_t x, int32_t y, int32_t z) const;
    Fluid fluidState(const CollisionBox &area) const;

    bool liquidAt(int32_t x, int32_t y, int32_t z, bool &lava, int32_t &depth) const;
    const std::vector<std::array<int32_t, 3>> &touchingLiquid(bool lava) const;
    bool touchesLiquid(bool lava) const;
    bool scanLiquids(bool lava, bool firstOnly, std::vector<std::array<int32_t, 3>> *found) const;
    MotionVector liquidFlow(int32_t x, int32_t y, int32_t z, bool lava, int32_t depth) const;
    bool closesFlow(int32_t x, int32_t y, int32_t z) const;
    void applyLiquidFlow(const std::vector<std::array<int32_t, 3>> &blocks, bool lava);
    void updateSwimming(bool inWater, MotionTick &tick);
    void updateSwimTravel();
    void applyBubbleColumn(const Fluid &fluid);
    bool insideBlockNamed(std::string_view name) const;
    const CollisionState *blockUnder(float distance) const;
    float jumpPreventionMultiplier() const;
    bool canClimbOut(float boxBottom) const;
    bool findSupportingBlock(const CollisionBox &area, std::array<int32_t, 3> &found) const;

    bool poseFits(float poseHeight) const;
    void updatePose(const MotionInput &input, MotionTick &tick);
    void updateGliding(const MotionInput &input, bool jumpPressed, MotionTick &tick);
    void updateInput(const MotionInput &input, MotionTick &tick);
    bool exposedToRain() const;

    void launchRiptide(int32_t level, MotionTick &tick);
    void updateSpinAttack(MotionTick &tick);
    void simulate();
    void runGroundAndAir();
    void runWater(const Fluid &fluid);
    void runLava();
    void runFlight(const MotionInput &input);
    void runGlide();
    void moveRelative(float speed);
    void applyKnockback();
    void applyJump();
    void applyClimbable();
    void applyPowderSnowTraversal();
    void applyHoneyWallSlide();
    void walkOnBlock(const CollisionState *block);
    void postCollisionMotion(const MotionVector &oldVelocity, bool oldOnGround, const CollisionState *blockUnderFeet);
    void move();
    MotionVector avoidEdge(const CollisionBox &box, MotionVector movement) const;
    void updateSupportingBlock(const MotionVector &requested);

    const BlockCollisions *table_ = nullptr;
    const CellLookup *lookup_ = nullptr;
    mutable std::shared_ptr<Scratch> scratch_ = std::make_shared<Scratch>();

    MotionVector feet_;
    MotionVector velocity_;
    MotionVector pendingKnockback_;
    bool hasKnockback_ = false;
    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    bool isSwimming_ = false;
    float swimAmount_ = 0.0f;
    bool stoppedSwimmingThisTick_ = false;
    float impulseSideways_ = 0.0f;
    float impulseForward_ = 0.0f;
    float width_ = 0.6f;
    float height_ = 1.8f;
    float scale_ = 1.0f;
    float gravity_ = 0.08f;
    float jumpHeight_ = 0.42f;
    float movementSpeed_ = 0.1f;
    float baseMovementSpeed_ = 0.1f;
    float airSpeed_ = 0.02f;
    float flySpeed_ = 0.05f;
    float verticalFlySpeed_ = 1.0f;
    float hunger_ = 20.0f;
    int32_t jumpDelay_ = 0;
    int32_t jumpBoostLevel_ = 0;
    int32_t levitationLevel_ = 0;
    int32_t gameType_ = 0;
    bool slowFalling_ = false;
    bool weaving_ = false;
    bool isSprinting_ = false;
    bool isSneaking_ = false;
    bool pressingSneak_ = false;
    bool pressingJump_ = false;
    bool jumping_ = false;
    bool serverSprint_ = false;
    bool serverSprintApplied_ = true;
    bool collideX_ = false;
    bool collideY_ = false;
    bool collideZ_ = false;
    bool onGround_ = false;
    bool penetratedLastFrame_ = false;
    bool stuckInCollider_ = false;
    bool affectedByGravity_ = true;
    bool immobile_ = false;
    bool mayFly_ = false;
    bool isFlying_ = false;
    bool noClip_ = false;
    bool hasSupportingBlock_ = false;
    std::array<int32_t, 3> supportingBlock_{};
    bool teleported_ = false;
    bool ready_ = false;
    bool jumpWasHeld_ = false;
    bool jumped_ = false;
    bool jumpArc_ = false;
    bool isGliding_ = false;
    bool isCrawling_ = false;
    bool forcedSneak_ = false;
    bool wearsElytra_ = false;
    int32_t depthStriderLevel_ = 0;
    int32_t soulSpeedLevel_ = 0;
    int32_t swiftSneakLevel_ = 0;
    int32_t flyToggleTicks_ = 0;
    int32_t spinAttackTicks_ = 0;
};

}
