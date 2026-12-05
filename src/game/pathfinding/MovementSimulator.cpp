#include "solar/game/pathfinding/MotionMath.h"

#include <algorithm>
#include <cmath>

namespace solar {

using namespace motion;

MovementSimulator::MovementSimulator() : table_(&BlockCollisions::shared()) {
    prepareSineTable();
}

void MovementSimulator::reset(const MotionVector &position) {
    feet_ = position;
    velocity_ = {};
    pendingKnockback_ = {};
    hasKnockback_ = false;
    onGround_ = false;
    collideX_ = false;
    collideY_ = false;
    collideZ_ = false;
    jumpDelay_ = 0;
    penetratedLastFrame_ = false;
    stuckInCollider_ = false;
    hasSupportingBlock_ = false;
    teleported_ = false;
    jumpArc_ = false;
    isGliding_ = false;
    isCrawling_ = false;
    forcedSneak_ = false;
    ready_ = true;
}

void MovementSimulator::hold() {
    velocity_ = {};
}

void MovementSimulator::teleport(const MotionVector &position) {
    if (!ready_) {
        reset(position);
        return;
    }
    feet_ = position;
    velocity_ = {};
    hasKnockback_ = false;
    teleported_ = true;
}

void MovementSimulator::anchor(const MotionVector &position) {
    feet_ = position;
}

void MovementSimulator::correct(const MotionVector &position, const MotionVector &motion, bool grounded) {
    if (!ready_) {
        reset(position);
    }
    feet_ = position;
    velocity_ = motion;
    onGround_ = grounded;
    hasKnockback_ = false;
}

void MovementSimulator::keepPendingKnockback(const MovementSimulator &live) {
    if (live.hasKnockback_) {
        pendingKnockback_ = live.pendingKnockback_;
        hasKnockback_ = true;
    }
}

void MovementSimulator::knockback(const MotionVector &motion) {
    pendingKnockback_ = motion;
    hasKnockback_ = true;
}

void MovementSimulator::setMovementSpeed(float current, float base) {
    float value = std::isfinite(current) && current >= 0.0f ? current : base;
    if (!std::isfinite(value) || value < 0.0f) {
        return;
    }
    baseMovementSpeed_ = isSprinting_ ? value / SprintSpeedMultiplier : value;
    movementSpeed_ = isSprinting_ ? baseMovementSpeed_ * SprintSpeedMultiplier : baseMovementSpeed_;
}

void MovementSimulator::setServerSprint(bool sprinting) {
    serverSprint_ = sprinting;
    serverSprintApplied_ = false;
}

void MovementSimulator::setGravity(bool affected) {
    affectedByGravity_ = affected;
}

void MovementSimulator::setImmobile(bool value) {
    immobile_ = value;
}

void MovementSimulator::setScale(float value) {
    if (std::isfinite(value) && value > 0.0f) {
        scale_ = value;
    }
}

void MovementSimulator::setAbilities(bool canFly, bool flying, bool clip, float horizontal, float vertical) {
    mayFly_ = canFly;
    isFlying_ = flying && canFly;
    noClip_ = clip;
    if (std::isfinite(horizontal) && horizontal > 0.0f) {
        flySpeed_ = horizontal;
    }
    if (std::isfinite(vertical) && vertical > 0.0f) {
        verticalFlySpeed_ = vertical;
    }
}

void MovementSimulator::setGameType(int32_t value) {
    gameType_ = value;
    if (gameType_ == GameSpectator) {
        mayFly_ = true;
        isFlying_ = true;
        noClip_ = true;
    }
}

void MovementSimulator::setEffects(int32_t jumpBoost, int32_t levitation, bool slow, bool weave) {
    weaving_ = weave;
    jumpBoostLevel_ = jumpBoost;
    levitationLevel_ = levitation;
    slowFalling_ = slow;
}

void MovementSimulator::takeSettings(const MovementSimulator &other) {
    movementSpeed_ = other.movementSpeed_;
    baseMovementSpeed_ = other.baseMovementSpeed_;
    affectedByGravity_ = other.affectedByGravity_;
    immobile_ = other.immobile_;
    scale_ = other.scale_;
    mayFly_ = other.mayFly_;
    noClip_ = other.noClip_;
    flySpeed_ = other.flySpeed_;
    verticalFlySpeed_ = other.verticalFlySpeed_;
    gameType_ = other.gameType_;
    jumpBoostLevel_ = other.jumpBoostLevel_;
    levitationLevel_ = other.levitationLevel_;
    slowFalling_ = other.slowFalling_;
    weaving_ = other.weaving_;
    hunger_ = other.hunger_;
}

void MovementSimulator::setHunger(float value) {
    hunger_ = value;
}

bool MovementSimulator::poseFits(float poseHeight) const {
    CollisionBox box = boundingBox();
    box.maxY = box.minY + poseHeight * scale_ - PoseFitInset;
    box.minY = box.minY + PoseFitInset;
    return !anyCollision(box);
}

void MovementSimulator::updatePose(const MotionInput &input, MotionTick &tick) {
    bool wasCrawling = isCrawling_;
    forcedSneak_ = false;
    bool crawl = false;
    if (!isFlying_ && !isGliding_ && !isSwimming_ && !noClip_ && !poseFits(StandingHeight)) {
        if (poseFits(SneakingHeight)) {
            forcedSneak_ = !input.sneak;
        } else if ((wasCrawling || swimAmount_ > 0.0f) && poseFits(LowPoseHeight)) {
            crawl = true;
        }
    }
    isCrawling_ = crawl;
    tick.startCrawling = crawl && !wasCrawling;
    tick.stopCrawling = !crawl && wasCrawling;
    tick.crawling = crawl;
    tick.forcedSneak = forcedSneak_;
}

void MovementSimulator::updateGliding(const MotionInput &input, bool jumpPressed, MotionTick &tick) {
    bool was = isGliding_;
    bool usable = input.elytra && !onGround_ && !isFlying_ && !noClip_ && levitationLevel_ <= 0 &&
                  !touchesLiquid(false) && !touchesLiquid(true);
    isGliding_ = usable && (was || jumpPressed);
    tick.startGliding = isGliding_ && !was;
    tick.stopGliding = !isGliding_ && was;
}

void MovementSimulator::updateInput(const MotionInput &input, MotionTick &tick) {
    yaw_ = input.yaw;
    pitch_ = input.pitch;
    pressingSneak_ = input.sneak;
    wearsElytra_ = input.elytra;
    depthStriderLevel_ = std::clamp(input.depthStrider, 0, DepthStriderMaxLevel);
    soulSpeedLevel_ = std::max(input.soulSpeed, 0);
    swiftSneakLevel_ = std::max(input.swiftSneak, 0);
    updatePose(input, tick);

    bool wantSprint = (input.sprint || isSprinting_) && input.forward > 0.0f && !input.sneak && !forcedSneak_ &&
                      !isCrawling_ && !isGliding_ && !input.usingItem && hunger_ > 6.0f;
    bool startSprint = wantSprint && !isSprinting_;
    bool stopSprint = !wantSprint && isSprinting_;
    if (!startSprint && !stopSprint && !serverSprintApplied_ && serverSprint_ != isSprinting_) {
        isSprinting_ = serverSprint_;
    } else if (startSprint) {
        isSprinting_ = true;
    } else if (stopSprint) {
        isSprinting_ = false;
    }
    serverSprintApplied_ = true;
    airSpeed_ = isSprinting_ ? SprintAirSpeed : WalkAirSpeed;
    movementSpeed_ = isSprinting_ ? baseMovementSpeed_ * SprintSpeedMultiplier : baseMovementSpeed_;
    tick.startSprinting = startSprint;
    tick.stopSprinting = stopSprint;

    if (flyToggleTicks_ > 0) {
        --flyToggleTicks_;
    }
    bool jumpPressed = input.jump && !jumpWasHeld_;
    jumpWasHeld_ = input.jump;
    bool toggledFlight = false;
    if (jumpPressed && mayFly_ && gameType_ != GameSpectator) {
        if (flyToggleTicks_ > 0) {
            isFlying_ = !isFlying_;
            tick.startFlying = isFlying_;
            tick.stopFlying = !isFlying_;
            flyToggleTicks_ = 0;
            toggledFlight = true;
        } else {
            flyToggleTicks_ = FlyToggleWindow;
        }
    }
    updateGliding(input, jumpPressed && !toggledFlight, tick);

    bool wantSneak = (input.sneak || forcedSneak_) && !isFlying_ && !isGliding_;
    tick.startSneaking = wantSneak && !isSneaking_;
    tick.stopSneaking = !wantSneak && isSneaking_;
    isSneaking_ = wantSneak;
    if (isCrawling_ || isGliding_) {
        height_ = LowPoseHeight;
    } else {
        height_ = isSneaking_ ? SneakingHeight : StandingHeight;
    }

    float sideways = std::clamp(input.sideways, -1.0f, 1.0f);
    float forward = std::clamp(input.forward, -1.0f, 1.0f);
    float lengthSquared = sideways * sideways + forward * forward;
    if (lengthSquared > 1.0f) {
        float inverse = 1.0f / std::sqrt(lengthSquared);
        sideways *= inverse;
        forward *= inverse;
    }
    float factor = input.usingItem ? ItemUseInput : 1.0f;
    if (isSneaking_ || isCrawling_) {
        factor *= std::min(1.0f, SneakInput + SwiftSneakPerLevel * static_cast<float>(swiftSneakLevel_));
    }
    tick.moveSideways = sideways * factor;
    tick.moveForward = forward * factor;
    impulseSideways_ = tick.moveSideways * 0.98f;
    impulseForward_ = tick.moveForward * 0.98f;

    jumping_ = input.jump;
    pressingJump_ = input.jump;
    jumpHeight_ = JumpVelocity;
    if (!pressingJump_) {
        jumpDelay_ = 0;
    }
    gravity_ = slowFalling_ ? SlowFallingGravity : NormalGravity;
}

bool MovementSimulator::exposedToRain() const {
    CollisionBox box = boundingBox();
    int32_t x = floorInt(feet_.x);
    int32_t z = floorInt(feet_.z);
    for (int32_t y = floorInt(box.maxY); y < SkyCheckTop; ++y) {
        if (cell(x, y, z).primary) {
            return false;
        }
    }
    return true;
}

void MovementSimulator::launchRiptide(int32_t level, MotionTick &tick) {
    float yawAngle = yaw_ * Pi / 180.0f;
    float pitchAngle = pitch_ * Pi / 180.0f;
    MotionVector push{-sine(yawAngle) * cosine(pitchAngle), -sine(pitchAngle), cosine(yawAngle) * cosine(pitchAngle)};
    float length = std::sqrt(push.lengthSquared());
    if (length <= 0.0f) {
        return;
    }
    float strength = 3.0f * (1.0f + static_cast<float>(level)) / 4.0f;
    velocity_ = velocity_ + push.scaled(strength / length);
    if (onGround_) {
        CollisionBox lifted = offset(boundingBox(), {0.0f, RiptideLift, 0.0f});
        if (!anyCollision(lifted)) {
            feet_.y += RiptideLift;
            onGround_ = false;
        }
    }
    tick.startSpinAttack = spinAttackTicks_ == 0;
    spinAttackTicks_ = SpinAttackTicks;
}

void MovementSimulator::updateSpinAttack(MotionTick &tick) {
    if (spinAttackTicks_ <= 0) {
        return;
    }
    --spinAttackTicks_;
    if (spinAttackTicks_ == 0) {
        tick.stopSpinAttack = true;
    }
}

MotionTick MovementSimulator::step(const MotionInput &input, const CellLookup &cells) {
    lookup_ = &cells;
    for (auto &entry : scratch_->cells) {
        entry.valid = false;
    }
    scratch_->liquidsValid = false;
    scratch_->liquidKnown = {};
    if (!boundedQuery(boundingBox())) {
        velocity_ = {};
        lookup_ = nullptr;
        MotionTick held;
        held.position = feet_;
        held.onGround = onGround_;
        return held;
    }
    MotionTick tick;
    jumped_ = false;
    bool knockbackPending = hasKnockback_;
    tick.knockback = pendingKnockback_;
    MotionInput effective = input;
    if (immobile_) {
        effective.forward = 0.0f;
        effective.sideways = 0.0f;
        effective.jump = false;
        if (isFlying_ || noClip_) {
            effective.sneak = false;
        }
    }
    updateInput(effective, tick);
    updateSwimming(touchesLiquid(false), tick);
    updateSpinAttack(tick);
    if (effective.riptide > 0 && !isFlying_ && !noClip_ &&
        (touchesLiquid(false) || (effective.raining && exposedToRain()))) {
        launchRiptide(effective.riptide, tick);
    }

    MotionVector start = feet_;
    if (teleported_) {
        teleported_ = false;
        velocity_ = {};
        jumpDelay_ = 0;
        if (!isFlying_) {
            applyJump();
        }
    } else if (isFlying_ || noClip_) {
        runFlight(effective);
    } else if (isGliding_) {
        applyKnockback();
        runGlide();
    } else {
        if (velocity_.lengthSquared() < 1.0E-12f) {
            velocity_ = {};
        }
        simulate();
    }
    if (isFlying_ && onGround_ && !noClip_ && gameType_ != GameSpectator) {
        isFlying_ = false;
        tick.stopFlying = true;
    }
    if (isGliding_ && onGround_) {
        isGliding_ = false;
        bool startedNow = tick.startGliding;
        tick.startGliding = false;
        tick.stopGliding = !startedNow;
        height_ = isSneaking_ ? SneakingHeight : StandingHeight;
    }
    tick.startedJump = jumped_;
    tick.knockedBack = knockbackPending && !hasKnockback_;
    if (jumped_) {
        jumpArc_ = true;
    } else if (onGround_ || isFlying_ || isGliding_) {
        jumpArc_ = false;
    }

    if (jumpDelay_ > 0) {
        --jumpDelay_;
    }
    tick.position = feet_;
    tick.movement = feet_ - start;
    tick.velocity = velocity_;
    tick.onGround = onGround_;
    tick.horizontalCollision = collideX_ || collideZ_;
    tick.verticalCollision = collideY_;
    tick.sneaking = isSneaking_;
    tick.sprinting = isSprinting_;
    tick.flying = isFlying_;
    tick.swimming = isSwimming_;
    tick.gliding = isGliding_;
    tick.jumping = jumpArc_;
    lookup_ = nullptr;
    return tick;
}

void MovementSimulator::simulate() {
    Fluid fluid = fluidState(boundingBox());
    const auto &water = touchingLiquid(false);
    const auto &lava = touchingLiquid(true);
    if (!water.empty() || (isSwimming_ && lava.empty() && fluid.water)) {
        applyKnockback();
        applyLiquidFlow(water, false);
        runWater(fluid);
        return;
    }
    if (!lava.empty()) {
        applyKnockback();
        applyLiquidFlow(lava, true);
        runLava();
        return;
    }
    runGroundAndAir();
}

void MovementSimulator::moveRelative(float speed) {
    float forward = impulseForward_;
    float sideways = impulseSideways_;
    float force = forward * forward + sideways * sideways;
    if (force < 1.0E-4f) {
        return;
    }
    force = speed / std::max(static_cast<float>(std::sqrt(static_cast<double>(force))), 1.0f);
    forward *= force;
    sideways *= force;
    float angle = yaw_ * Pi;
    angle = angle / 180.0f;
    float sin = sine(angle);
    float cos = cosine(angle);
    float dx = sideways * cos;
    dx = dx - forward * sin;
    float dz = forward * cos;
    dz = dz + sideways * sin;
    velocity_ = {velocity_.x + dx, velocity_.y + 0.0f, velocity_.z + dz};
}

void MovementSimulator::applyKnockback() {
    if (hasKnockback_) {
        velocity_ = pendingKnockback_;
        hasKnockback_ = false;
    }
}

void MovementSimulator::applyJump() {
    if (!jumping_ || !onGround_ || jumpDelay_ > 0) {
        return;
    }
    float x = velocity_.x;
    float y = std::max(velocity_.y,
                       jumpHeight_ * jumpPreventionMultiplier() + JumpBoostStep * static_cast<float>(jumpBoostLevel_));
    float z = velocity_.z;
    jumpDelay_ = JumpDelayTicks;
    jumped_ = true;
    if (isSprinting_) {
        float direction = yaw_ * 0.017453292f;
        x -= sine(direction) * SprintJumpImpulse;
        z += cosine(direction) * SprintJumpImpulse;
    }
    velocity_ = {x, y, z};
}

void MovementSimulator::applyClimbable() {
    if (!climbable(floorInt(feet_.x), floorInt(feet_.y), floorInt(feet_.z))) {
        return;
    }
    float y = std::max(velocity_.y, -ClimbSpeed);
    if (pressingJump_ || collideX_ || collideZ_) {
        y = ClimbSpeed;
    }
    if (isSneaking_ && y < 0.0f) {
        y = 0.0f;
    }
    velocity_.y = y;
}

void MovementSimulator::applyPowderSnowTraversal() {
    if (!insideBlockNamed("powder_snow")) {
        return;
    }
    if (pressingSneak_) {
        velocity_.y = -0.15f;
    }
}

void MovementSimulator::applyHoneyWallSlide() {
    CollisionBox box = grow(boundingBox(), 1.0E-3f, 0.0f, 1.0E-3f);
    int32_t maximumX = static_cast<int32_t>(std::ceil(box.maxX));
    int32_t maximumY = static_cast<int32_t>(std::ceil(box.maxY));
    int32_t maximumZ = static_cast<int32_t>(std::ceil(box.maxZ));
    for (int32_t x = floorInt(box.minX); x < maximumX; ++x) {
        for (int32_t y = floorInt(box.minY); y < maximumY; ++y) {
            for (int32_t z = floorInt(box.minZ); z < maximumZ; ++z) {
                CollisionBox block{float(x), float(y), float(z), x + 1.0f, y + 1.0f, z + 1.0f};
                if (!named(blockView(x, y, z), "honey_block") || !box.intersects(block)) {
                    continue;
                }
                velocity_ = {velocity_.x * 0.4f, std::max(-0.12f, velocity_.y), velocity_.z * 0.4f};
            }
        }
    }
}

void MovementSimulator::walkOnBlock(const CollisionState *block) {
    if (!onGround_ || isSneaking_) {
        return;
    }
    if (!named(block, "slime") && !named(block, "honey_block")) {
        return;
    }
    float vertical = std::abs(velocity_.y);
    if (vertical < 0.1f && !pressingSneak_) {
        float multiplier = 0.4f + vertical * 0.2f;
        velocity_ = {velocity_.x * multiplier, velocity_.y, velocity_.z * multiplier};
    }
}

void MovementSimulator::postCollisionMotion(const MotionVector &oldVelocity, bool oldOnGround,
                                            const CollisionState *blockUnderFeet) {
    float x = collideX_ ? 0.0f : velocity_.x;
    float y = velocity_.y;
    float z = collideZ_ ? 0.0f : velocity_.z;
    if (!oldOnGround && collideY_) {
        if (oldVelocity.y >= 0.0f || pressingSneak_) {
            y = 0.0f;
        } else if (named(blockUnderFeet, "slime")) {
            y = -oldVelocity.y;
            if (std::abs(y) < 1.0E-4f) {
                y = 0.0f;
            }
        } else if (named(blockUnderFeet, "bed")) {
            y = std::min(-BedBounce * oldVelocity.y, BedBounceLimit);
        } else {
            y = 0.0f;
        }
    } else if (collideY_) {
        y = 0.0f;
    }
    velocity_ = {x, y, z};
}

void MovementSimulator::runGroundAndAir() {
    const CollisionState *under = blockUnder(0.5f);
    float frictionFactor = AirFriction;
    float acceleration = airSpeed_;
    if (onGround_) {
        float speed = movementSpeed_;
        float soulSpeed = 1.0f + SoulSpeedPerLevel * static_cast<float>(soulSpeedLevel_);
        if (named(under, "soul_sand")) {
            speed *= soulSpeedLevel_ > 0 ? std::max(SoulSandSpeed, soulSpeed) : SoulSandSpeed;
        } else if (soulSpeedLevel_ > 0 && named(under, "soul_soil")) {
            speed *= soulSpeed;
        }
        frictionFactor *= friction(under);
        float cubed = frictionFactor * frictionFactor;
        cubed = cubed * frictionFactor;
        acceleration = speed * (0.16277136f / cubed);
    }

    applyKnockback();
    moveRelative(acceleration);
    applyJump();
    bool scaffoldDescend = false;
    bool scaffolding = named(blockView(floorInt(feet_.x), floorInt(feet_.y), floorInt(feet_.z)), "scaffolding") ||
                       (hasSupportingBlock_ &&
                        named(blockView(supportingBlock_[0], supportingBlock_[1], supportingBlock_[2]), "scaffolding"));
    if (scaffolding) {
        if (pressingSneak_) {
            velocity_.y = -0.15f;
            scaffoldDescend = true;
        } else if (pressingJump_) {
            velocity_.y = 0.15f;
        }
    }
    applyPowderSnowTraversal();
    applyClimbable();

    bool cobweb = insideBlockNamed("web");
    bool powderSnow = !cobweb && insideBlockNamed("powder_snow");
    bool berryBush = !cobweb && !powderSnow && insideBlockNamed("sweet_berry_bush");
    if (cobweb) {
        float horizontal = weaving_ ? 0.5f : 0.25f;
        float vertical = weaving_ ? 0.25f : 0.05f;
        velocity_ = {velocity_.x * horizontal, velocity_.y * vertical, velocity_.z * horizontal};
    } else if (powderSnow) {
        velocity_ = {velocity_.x * 0.9f, velocity_.y * 1.5f, velocity_.z * 0.9f};
    } else if (berryBush) {
        velocity_ = {velocity_.x * 0.8f, velocity_.y * 0.75f, velocity_.z * 0.8f};
    }

    MotionVector oldVelocity = velocity_;
    bool oldOnGround = onGround_;
    float oldY = feet_.y;
    move();

    if (hasSupportingBlock_) {
        under = blockView(supportingBlock_[0], supportingBlock_[1], supportingBlock_[2]);
    } else {
        under = blockUnder(0.2f);
        if (!under) {
            const CollisionState *below = blockView(floorInt(feet_.x), floorInt(feet_.y) - 1, floorInt(feet_.z));
            if (below) {
                const std::string &name = table_->name(*below);
                if (name.find("wall") != std::string::npos || name.find("fence") != std::string::npos) {
                    under = below;
                }
            }
        }
    }

    if (oldY == feet_.y) {
        walkOnBlock(under);
    }
    postCollisionMotion(oldVelocity, oldOnGround, under);

    if (!oldOnGround && onGround_) {
        jumpDelay_ = 0;
    }
    if (cobweb || powderSnow || berryBush) {
        velocity_ = {};
    }

    float x = velocity_.x;
    float y = velocity_.y;
    float z = velocity_.z;
    if (!scaffoldDescend && levitationLevel_ > 0) {
        float levitationSpeed = LevitationMultiplier * static_cast<float>(levitationLevel_);
        y += (levitationSpeed - y) * 0.2f;
    } else if (!scaffoldDescend && affectedByGravity_) {
        y -= y < 0.0f ? gravity_ : NormalGravity;
        y *= GravityMultiplier;
    }
    x *= frictionFactor;
    z *= frictionFactor;
    velocity_ = {x, y, z};
    applyHoneyWallSlide();
}

void MovementSimulator::runWater(const Fluid &fluid) {
    if (isSwimming_) {
        float strider = std::clamp(float(depthStriderLevel_), 0.0f, float(DepthStriderMaxLevel)) /
                        float(DepthStriderMaxLevel) * (onGround_ ? 1.0f : 0.5f);
        moveRelative(WaterAcceleration + (baseMovementSpeed_ - WaterAcceleration) * strider);
        updateSwimTravel();
        move();
        if (collideX_) {
            velocity_.x = 0.0f;
        }
        if (collideY_) {
            velocity_.y = 0.0f;
        }
        if (collideZ_) {
            velocity_.z = 0.0f;
        }
        float horizontalDrag = isSprinting_ ? WaterFastDrag : WaterDrag;
        velocity_ = {velocity_.x * horizontalDrag, velocity_.y * WaterDrag, velocity_.z * horizontalDrag};
        if (levitationLevel_ > 0) {
            float target = float(levitationLevel_) * LevitationMultiplier;
            velocity_.y += (target - velocity_.y) * 0.2f;
        }
        return;
    }
    if (jumping_) {
        velocity_.y += WaterAscent;
    }
    float drag = WaterDrag;
    float acceleration = WaterAcceleration;
    float strider = std::clamp(float(depthStriderLevel_), 0.0f, float(DepthStriderMaxLevel));
    if (!onGround_) {
        strider *= 0.5f;
    }
    if (strider > 0.0f) {
        float blend = strider / static_cast<float>(DepthStriderMaxLevel);
        drag += (DepthStriderDrag - drag) * blend;
        acceleration += (baseMovementSpeed_ - acceleration) * blend;
    }
    if (onGround_) {
        float groundFriction = AirFriction * friction(blockUnder(0.5f));
        acceleration = movementSpeed_ * (0.16277136f / (groundFriction * groundFriction * groundFriction));
    }
    moveRelative(acceleration);

    float boxBottom = boundingBox().minY;
    move();

    if (collideX_) {
        velocity_.x = 0.0f;
    }
    if (collideY_) {
        velocity_.y = 0.0f;
    }
    if (collideZ_) {
        velocity_.z = 0.0f;
    }
    velocity_ = velocity_.scaled(drag);
    if (levitationLevel_ > 0) {
        float target = static_cast<float>(levitationLevel_) * LevitationMultiplier;
        velocity_.y = velocity_.y + (target - velocity_.y) * 0.2f;
    } else if (affectedByGravity_ && !isSwimming_) {
        velocity_.y = velocity_.y - SwimlessWaterGravity;
    }

    if ((collideX_ || collideZ_) && canClimbOut(boxBottom)) {
        velocity_.y = LedgeClimb;
    }
    applyBubbleColumn(fluid);
}

void MovementSimulator::runLava() {
    if (jumping_) {
        velocity_.y = velocity_.y + WaterAscent;
    }
    float boxBottom = boundingBox().minY;
    moveRelative(WaterAcceleration);
    move();

    velocity_ = velocity_.scaled(LavaDrag);
    if (levitationLevel_ > 0) {
        float target = static_cast<float>(levitationLevel_) * LevitationMultiplier;
        velocity_.y = velocity_.y + (target - velocity_.y) * 0.2f;
    } else if (affectedByGravity_) {
        velocity_.y = velocity_.y - WaterGravity;
    }
    if ((collideX_ || collideZ_) && canClimbOut(boxBottom)) {
        velocity_.y = LedgeClimb;
    }
}

void MovementSimulator::runFlight(const MotionInput &input) {
    applyKnockback();
    float speed = flySpeed_ * (isSprinting_ ? 2.0f : 1.0f);
    moveRelative(speed);
    float vertical = flySpeed_ * 3.0f * verticalFlySpeed_;
    if (input.jump) {
        velocity_.y += vertical;
    }
    if (input.sneak) {
        velocity_.y -= vertical;
    }
    if (noClip_) {
        if (!boundedQuery(extend(boundingBox(), velocity_))) {
            velocity_ = {};
            return;
        }
        feet_ = feet_ + velocity_;
        onGround_ = false;
        collideX_ = false;
        collideY_ = false;
        collideZ_ = false;
    } else {
        move();
        if (collideX_) {
            velocity_.x = 0.0f;
        }
        if (collideY_) {
            velocity_.y = 0.0f;
        }
        if (collideZ_) {
            velocity_.z = 0.0f;
        }
    }
    velocity_ = {velocity_.x * AirFriction, velocity_.y * 0.6f, velocity_.z * AirFriction};
}

void MovementSimulator::runGlide() {
    float pitchAngle = pitch_ * Pi / 180.0f;
    float yawAngle = yaw_ * Pi / 180.0f;
    float pitchCosine = cosine(pitchAngle);
    MotionVector look{-sine(yawAngle) * pitchCosine, -sine(pitchAngle), cosine(yawAngle) * pitchCosine};
    float lookHorizontal = std::sqrt(look.x * look.x + look.z * look.z);
    float speedHorizontal = std::sqrt(velocity_.horizontalLengthSquared());
    float lift = pitchCosine * pitchCosine;
    float fall = slowFalling_ && velocity_.y <= 0.0f ? SlowFallingGravity : NormalGravity;
    if (affectedByGravity_) {
        velocity_.y += fall * (-1.0f + lift * GlideLift);
    }
    if (lookHorizontal > 0.0f) {
        if (velocity_.y < 0.0f) {
            float converted = velocity_.y * -GlideFallConversion * lift;
            velocity_ = {velocity_.x + look.x * converted / lookHorizontal, velocity_.y + converted,
                         velocity_.z + look.z * converted / lookHorizontal};
        }
        if (pitchAngle < 0.0f) {
            float converted = speedHorizontal * -sine(pitchAngle) * GlideClimbConversion;
            velocity_ = {velocity_.x - look.x * converted / lookHorizontal, velocity_.y + converted * GlideClimbBoost,
                         velocity_.z - look.z * converted / lookHorizontal};
        }
        velocity_.x += (look.x / lookHorizontal * speedHorizontal - velocity_.x) * GlideAlignment;
        velocity_.z += (look.z / lookHorizontal * speedHorizontal - velocity_.z) * GlideAlignment;
    }
    velocity_ = {velocity_.x * GlideHorizontalDrag, velocity_.y * GlideVerticalDrag, velocity_.z * GlideHorizontalDrag};
    move();
    if (collideX_) {
        velocity_.x = 0.0f;
    }
    if (collideY_) {
        velocity_.y = 0.0f;
    }
    if (collideZ_) {
        velocity_.z = 0.0f;
    }
}

}
