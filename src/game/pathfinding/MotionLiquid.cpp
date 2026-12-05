#include "solar/game/pathfinding/MotionMath.h"

#include <algorithm>
#include <cmath>

namespace solar {

using namespace motion;

namespace {

constexpr float WaterFlowStrength = 0.014f;
constexpr float LavaFlowStrength = 0.0035f;
constexpr float SwimDescent = 0.04f;
constexpr float SwimPoseHeight = 0.6f;
constexpr float SwimEyeProbe = 1.62f;

struct FlowFace {
    int32_t dx;
    int32_t dz;
};

constexpr FlowFace FlowFaces[] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};

float surfaceHeight(int32_t depth) {
    if (depth >= 8) {
        return 1.0f;
    }
    return static_cast<float>(9 - depth) / 9.0f;
}

int32_t decay(int32_t depth) {
    return depth >= 8 ? 0 : depth;
}

float length(const MotionVector &vector) {
    return std::sqrt(vector.lengthSquared());
}

}

bool MovementSimulator::liquidAt(int32_t x, int32_t y, int32_t z, bool &lava, int32_t &depth) const {
    MotionCell here = cell(x, y, z);
    for (const CollisionState *state : {here.extra, here.primary}) {
        if (!state) {
            continue;
        }
        const std::string &name = table_->name(*state);
        if (name == "bubble_column") {
            lava = false;
            depth = 0;
            return true;
        }
        bool water = name == "water" || name == "flowing_water";
        bool molten = name == "lava" || name == "flowing_lava";
        if (water || molten) {
            lava = molten;
            depth = std::max<int32_t>(state->face, 0);
            return true;
        }
    }
    return false;
}

bool MovementSimulator::scanLiquids(bool lava, bool firstOnly, std::vector<std::array<int32_t, 3>> *found) const {
    CollisionBox box = boundingBox();
    float insetX = lava ? 0.1f : FluidHorizontalInset;
    float insetY = lava ? 0.4f : FluidVerticalInset;
    float minX = box.minX + insetX;
    float maxX = box.maxX - insetX;
    float minY = box.minY + insetY;
    float maxY = box.maxY - insetY;
    float minZ = box.minZ + insetX;
    float maxZ = box.maxZ - insetX;
    if (minX > maxX) {
        minX = maxX = (box.minX + box.maxX) * 0.5f;
    }
    if (minY > maxY) {
        minY = maxY = (box.minY + box.maxY) * 0.5f;
    }
    if (minZ > maxZ) {
        minZ = maxZ = (box.minZ + box.maxZ) * 0.5f;
    }
    if (!boundedQuery(box)) {
        return false;
    }
    bool touched = false;
    for (int32_t x = floorInt(minX); x < floorInt(maxX + 1.0f); ++x) {
        for (int32_t y = floorInt(minY); y < floorInt(maxY + 1.0f); ++y) {
            for (int32_t z = floorInt(minZ); z < floorInt(maxZ + 1.0f); ++z) {
                bool isLava = false;
                int32_t depth = 0;
                if (!liquidAt(x, y, z, isLava, depth) || isLava != lava) {
                    continue;
                }
                float surface = static_cast<float>(y) + surfaceHeight(depth);
                if (maxY > static_cast<float>(y) && minY < surface) {
                    if (firstOnly) {
                        return true;
                    }
                    touched = true;
                    if (found) {
                        found->push_back({x, y, z});
                    }
                }
            }
        }
    }
    return touched;
}

bool MovementSimulator::touchesLiquid(bool lava) const {
    CollisionBox box = boundingBox();
    const auto &old = scratch_->liquidBox;
    bool same = box.minX == old.minX && box.minY == old.minY && box.minZ == old.minZ && box.maxX == old.maxX &&
                box.maxY == old.maxY && box.maxZ == old.maxZ;
    if (!same) {
        scratch_->liquidBox = box;
        scratch_->liquidsValid = false;
        scratch_->liquidKnown = {};
    }
    size_t kind = lava ? 1 : 0;
    if (scratch_->liquidsValid) {
        return !scratch_->liquids[kind].empty();
    }
    if (!scratch_->liquidKnown[kind]) {
        scratch_->liquidPresent[kind] = scanLiquids(lava, true, nullptr);
        scratch_->liquidKnown[kind] = true;
    }
    return scratch_->liquidPresent[kind];
}

const std::vector<std::array<int32_t, 3>> &MovementSimulator::touchingLiquid(bool lava) const {
    CollisionBox box = boundingBox();
    const auto &old = scratch_->liquidBox;
    bool same = box.minX == old.minX && box.minY == old.minY && box.minZ == old.minZ && box.maxX == old.maxX &&
                box.maxY == old.maxY && box.maxZ == old.maxZ;
    if (!scratch_->liquidsValid || !same) {
        for (auto &liquid : scratch_->liquids) {
            liquid.clear();
        }
        if (boundedQuery(box)) {
            auto bounds = [&](bool molten) {
                float horizontal = molten ? 0.1f : FluidHorizontalInset;
                float vertical = molten ? 0.4f : FluidVerticalInset;
                CollisionBox result{box.minX + horizontal, box.minY + vertical, box.minZ + horizontal,
                                    box.maxX - horizontal, box.maxY - vertical, box.maxZ - horizontal};
                if (result.minX > result.maxX) {
                    result.minX = result.maxX = (box.minX + box.maxX) * 0.5f;
                }
                if (result.minY > result.maxY) {
                    result.minY = result.maxY = (box.minY + box.maxY) * 0.5f;
                }
                if (result.minZ > result.maxZ) {
                    result.minZ = result.maxZ = (box.minZ + box.maxZ) * 0.5f;
                }
                return result;
            };
            auto water = bounds(false);
            auto lavaBox = bounds(true);
            for (int32_t x = floorInt(std::min(water.minX, lavaBox.minX));
                 x < floorInt(std::max(water.maxX, lavaBox.maxX) + 1.0f); ++x) {
                for (int32_t y = floorInt(std::min(water.minY, lavaBox.minY));
                     y < floorInt(std::max(water.maxY, lavaBox.maxY) + 1.0f); ++y) {
                    for (int32_t z = floorInt(std::min(water.minZ, lavaBox.minZ));
                         z < floorInt(std::max(water.maxZ, lavaBox.maxZ) + 1.0f); ++z) {
                        bool molten = false;
                        int32_t depth = 0;
                        if (!liquidAt(x, y, z, molten, depth)) {
                            continue;
                        }
                        const auto &probe = molten ? lavaBox : water;
                        if (x < floorInt(probe.minX) || x >= floorInt(probe.maxX + 1.0f) || y < floorInt(probe.minY) ||
                            y >= floorInt(probe.maxY + 1.0f) || z < floorInt(probe.minZ) ||
                            z >= floorInt(probe.maxZ + 1.0f)) {
                            continue;
                        }
                        if (probe.maxY > float(y) && probe.minY < float(y) + surfaceHeight(depth)) {
                            scratch_->liquids[molten ? 1 : 0].push_back({x, y, z});
                        }
                    }
                }
            }
        }
        scratch_->liquidBox = box;
        scratch_->liquidsValid = true;
        scratch_->liquidKnown = {true, true};
        scratch_->liquidPresent = {!scratch_->liquids[0].empty(), !scratch_->liquids[1].empty()};
    }
    return scratch_->liquids[lava ? 1 : 0];
}

bool MovementSimulator::closesFlow(int32_t x, int32_t y, int32_t z) const {
    const CollisionState *state = cellState(x, y, z);
    if (!state) {
        return false;
    }
    std::vector<CollisionBox> boxes;
    BlockCollisions::Lookup neighbours = [this](int32_t nx, int32_t ny, int32_t nz) {
        return cellState(nx, ny, nz);
    };
    table_->boxes(*state, x, y, z, neighbours, boxes);
    return !boxes.empty();
}

MotionVector MovementSimulator::liquidFlow(int32_t x, int32_t y, int32_t z, bool lava, int32_t depth) const {
    int32_t current = decay(depth);
    MotionVector flow;
    for (const FlowFace &face : FlowFaces) {
        int32_t nx = x + face.dx;
        int32_t nz = z + face.dz;
        MotionVector direction{static_cast<float>(face.dx), 0.0f, static_cast<float>(face.dz)};
        bool neighbourLava = false;
        int32_t neighbourDepth = 0;
        if (liquidAt(nx, y, nz, neighbourLava, neighbourDepth) && neighbourLava == lava) {
            if (!closesFlow(x, y, z) && !closesFlow(nx, y, nz)) {
                flow = flow + direction.scaled(static_cast<float>(decay(neighbourDepth) - current));
            }
            continue;
        }
        if (closesFlow(x, y, z) || closesFlow(nx, y, nz)) {
            continue;
        }
        bool lowerLava = false;
        int32_t lowerDepth = 0;
        if (liquidAt(nx, y - 1, nz, lowerLava, lowerDepth) && lowerLava == lava) {
            flow = flow + direction.scaled(static_cast<float>(decay(lowerDepth) - current + 8));
        }
    }
    if (depth >= 8) {
        for (const FlowFace &face : FlowFaces) {
            if (closesFlow(x + face.dx, y, z + face.dz) || closesFlow(x + face.dx, y + 1, z + face.dz)) {
                float size = length(flow);
                if (size > 1.0E-4f) {
                    flow = flow.scaled(1.0f / size);
                }
                flow.y -= 6.0f;
                break;
            }
        }
    }
    float size = length(flow);
    return size > 1.0E-4f ? flow.scaled(1.0f / size) : MotionVector{};
}

void MovementSimulator::applyLiquidFlow(const std::vector<std::array<int32_t, 3>> &blocks, bool lava) {
    MotionVector flow;
    for (const std::array<int32_t, 3> &block : blocks) {
        bool isLava = false;
        int32_t depth = 0;
        if (liquidAt(block[0], block[1], block[2], isLava, depth) && isLava == lava) {
            flow = flow + liquidFlow(block[0], block[1], block[2], lava, depth);
        }
    }
    float size = length(flow);
    if (size >= 1.0E-4f) {
        velocity_ = velocity_ + flow.scaled((lava ? LavaFlowStrength : WaterFlowStrength) / size);
    }
}

void MovementSimulator::updateSwimming(bool inWater, MotionTick &tick) {
    stoppedSwimmingThisTick_ = false;
    bool headLava = false;
    int32_t headDepth = 0;
    float eyeY = feet_.y + SwimEyeProbe * scale_;
    int32_t eyeBlock = floorInt(eyeY);
    bool headInWater = liquidAt(floorInt(feet_.x), eyeBlock, floorInt(feet_.z), headLava, headDepth) && !headLava &&
                       eyeY < static_cast<float>(eyeBlock) + surfaceHeight(headDepth);
    bool movingForward = impulseForward_ > 0.0f;
    if (isSwimming_ && (!isSprinting_ || !movingForward || !inWater || isFlying_ || isGliding_)) {
        isSwimming_ = false;
        stoppedSwimmingThisTick_ = true;
        tick.stopSwimming = true;
    } else if (!isSwimming_ && isSprinting_ && movingForward && inWater && headInWater && !isFlying_ && !isGliding_) {
        isSwimming_ = true;
        tick.startSwimming = true;
    }
    swimAmount_ = std::clamp(swimAmount_ + (isSwimming_ ? 0.2f : -0.2f), 0.0f, 1.0f);
    if (isSwimming_) {
        height_ = SwimPoseHeight;
    }
}

void MovementSimulator::updateSwimTravel() {
    if (!isSwimming_) {
        return;
    }
    float targetY = -sine(pitch_ * Pi / 180.0f);
    float rate = targetY < -0.2f ? 0.085f : 0.06f;
    velocity_.y += (targetY - velocity_.y) * rate;
}

void MovementSimulator::applyBubbleColumn(const Fluid &fluid) {
    if (fluid.bubbleDirection == 0) {
        return;
    }
    if (fluid.bubbleDirection < 0) {
        velocity_.y = std::max(fluid.bubbleSurface ? -0.9f : -0.3f, velocity_.y - 0.03f);
    } else {
        velocity_.y = fluid.bubbleSurface ? std::min(1.8f, velocity_.y + 0.1f) : std::min(0.7f, velocity_.y + 0.06f);
    }
}

}
