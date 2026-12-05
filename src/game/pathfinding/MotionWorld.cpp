#include "solar/game/pathfinding/MotionMath.h"

#include <cfloat>

namespace solar {

using namespace motion;

namespace {

constexpr float ScaffoldingTopTolerance = 1.0e-3f;

}

CollisionBox MovementSimulator::boundingBox() const {
    float halfWidth = width_ * 0.5f * scale_;
    float scaledHeight = height_ * scale_;
    return {
        feet_.x - halfWidth + 1.0E-4f, feet_.y,
        feet_.z - halfWidth + 1.0E-4f, feet_.x + halfWidth - 1.0E-4f,
        feet_.y + scaledHeight,        feet_.z + halfWidth - 1.0E-4f,
    };
}

MotionCell MovementSimulator::cell(int32_t x, int32_t y, int32_t z) const {
    if (!lookup_) {
        return {};
    }
    std::array<int32_t, 3> key{x, y, z};
    auto &entry = scratch_->cells[CellHash{}(key) % scratch_->cells.size()];
    if (entry.valid && entry.key == key) {
        return entry.value;
    }
    entry.key = key;
    entry.value = (*lookup_)(x, y, z);
    entry.valid = true;
    return entry.value;
}

const CollisionState *MovementSimulator::cellState(int32_t x, int32_t y, int32_t z) const {
    return cell(x, y, z).primary;
}

bool MovementSimulator::named(const CollisionState *state, std::string_view name) const {
    return table_->named(state, name);
}

std::vector<CollisionBox> MovementSimulator::collisionBoxes(const CollisionBox &area) const {
    std::vector<CollisionBox> found;
    scanCollisions(area, &found);
    return found;
}

bool MovementSimulator::anyCollision(const CollisionBox &area) const {
    return scanCollisions(area, nullptr);
}

bool MovementSimulator::scanCollisions(const CollisionBox &area, std::vector<CollisionBox> *found) const {
    if (!boundedQuery(area)) {
        if (found) {
            found->push_back(area);
        }
        return true;
    }
    auto &boxes = scratch_->shapes;
    BlockCollisions::Lookup neighbours = [this](int32_t x, int32_t y, int32_t z) {
        return cellState(x, y, z);
    };
    int32_t minX = floorInt(area.minX) - 1;
    int32_t minY = floorInt(area.minY) - 1;
    int32_t minZ = floorInt(area.minZ) - 1;
    int32_t maxX = floorInt(area.maxX) + 1;
    int32_t maxY = floorInt(area.maxY) + 1;
    int32_t maxZ = floorInt(area.maxZ) + 1;
    for (int32_t x = minX; x <= maxX; ++x) {
        for (int32_t z = minZ; z <= maxZ; ++z) {
            for (int32_t y = minY; y <= maxY; ++y) {
                const CollisionState *state = cellState(x, y, z);
                if (!state || named(state, "powder_snow")) {
                    continue;
                }
                boxes.clear();
                table_->boxes(*state, x, y, z, neighbours, boxes);
                bool scaffolding = named(state, "scaffolding");
                for (const CollisionBox &box : boxes) {
                    if (scaffolding && (pressingSneak_ || feet_.y < box.maxY - ScaffoldingTopTolerance)) {
                        continue;
                    }
                    if (box.intersects(area)) {
                        if (!found) {
                            return true;
                        }
                        found->push_back(box);
                    }
                }
            }
        }
    }
    return found && !found->empty();
}

const CollisionState *MovementSimulator::blockView(int32_t x, int32_t y, int32_t z) const {
    MotionCell here = cell(x, y, z);
    const CollisionState *state = here.primary;
    if (!state) {
        return nullptr;
    }
    const std::string &name = table_->name(*state);
    bool relevant = state->shape < 0 || (state->flags & (CollisionClimbable | CollisionLiquid)) ||
                    friction(state) != 0.6f || name.find("water") != std::string::npos ||
                    name.find("lava") != std::string::npos;
    if (!relevant && state->shape >= 0) {
        std::vector<CollisionBox> boxes;
        BlockCollisions::Lookup neighbours = [this](int32_t nx, int32_t ny, int32_t nz) {
            return cellState(nx, ny, nz);
        };
        table_->boxes(*state, x, y, z, neighbours, boxes);
        relevant = !boxes.empty();
    }
    if (!relevant) {
        static constexpr std::string_view Special[] = {
            "web",    "sweet_berry_bush", "honey_block",  "slime",       "bed",          "soul_sand",
            "bamboo", "scaffolding",      "moving_block", "powder_snow", "bubble_column"};
        for (std::string_view special : Special) {
            relevant = relevant || name.find(special) != std::string::npos;
        }
    }
    return relevant ? state : nullptr;
}

float MovementSimulator::friction(const CollisionState *state) const {
    if (!state) {
        return 0.6f;
    }
    const std::string &name = table_->name(*state);
    if (name == "blue_ice") {
        return 0.989f;
    }
    if (name == "ice" || name == "packed_ice" || name == "frosted_ice") {
        return 0.98f;
    }
    if (name == "slime" || name == "honey_block") {
        return 0.8f;
    }
    return 0.6f;
}

bool MovementSimulator::climbable(int32_t x, int32_t y, int32_t z) const {
    MotionCell here = cell(x, y, z);
    return (here.primary && (here.primary->flags & CollisionClimbable)) ||
           (here.extra && (here.extra->flags & CollisionClimbable));
}

MovementSimulator::Fluid MovementSimulator::fluidState(const CollisionBox &area) const {
    Fluid fluid;
    float minX = area.minX + FluidHorizontalInset;
    float maxX = area.maxX - FluidHorizontalInset;
    float minZ = area.minZ + FluidHorizontalInset;
    float maxZ = area.maxZ - FluidHorizontalInset;
    float minY = area.minY + FluidVerticalInset;
    float maxY = area.maxY - FluidVerticalInset;
    if (minY > maxY) {
        minY = (area.minY + area.maxY) * 0.5f;
        maxY = minY;
    }
    auto kind = [&](const CollisionState *state, bool &water, bool &lava, int &bubble) {
        if (!state) {
            return;
        }
        const std::string &name = table_->name(*state);
        if (name == "bubble_column") {
            water = true;
            bubble = state->face > 0 ? -1 : 1;
        } else if (name.find("water") != std::string::npos) {
            water = true;
        }
        if (name.find("lava") != std::string::npos) {
            lava = true;
        }
    };
    for (int32_t x = floorInt(minX); x <= floorInt(maxX); ++x) {
        for (int32_t y = floorInt(minY); y <= floorInt(maxY); ++y) {
            for (int32_t z = floorInt(minZ); z <= floorInt(maxZ); ++z) {
                MotionCell here = cell(x, y, z);
                bool water = false;
                bool lava = false;
                int bubble = 0;
                kind(here.primary, water, lava, bubble);
                kind(here.extra, water, lava, bubble);
                if (!water && !lava) {
                    continue;
                }
                fluid.water = fluid.water || water;
                fluid.lava = fluid.lava || lava;
                if (bubble != 0 && fluid.bubbleDirection == 0) {
                    fluid.bubbleDirection = bubble;
                    fluid.bubbleSurface = blockView(x, y + 1, z) == nullptr;
                }
            }
        }
    }
    return fluid;
}

bool MovementSimulator::insideBlockNamed(std::string_view name) const {
    CollisionBox box = boundingBox();
    int32_t minX = floorInt(box.minX - 1.0f);
    int32_t minY = floorInt(box.minY - 1.0f);
    int32_t minZ = floorInt(box.minZ - 1.0f);
    int32_t maxX = floorInt(box.maxX + 1.0f);
    int32_t maxY = floorInt(box.maxY + 1.0f);
    int32_t maxZ = floorInt(box.maxZ + 1.0f);
    for (int32_t x = minX; x <= maxX; ++x) {
        for (int32_t y = minY; y <= maxY; ++y) {
            for (int32_t z = minZ; z <= maxZ; ++z) {
                if (!named(blockView(x, y, z), name)) {
                    continue;
                }
                CollisionBox block{float(x), float(y), float(z), x + 1.0f, y + 1.0f, z + 1.0f};
                if (box.intersects(block)) {
                    return true;
                }
            }
        }
    }
    return false;
}

const CollisionState *MovementSimulator::blockUnder(float distance) const {
    float y = feet_.y + -distance;
    return blockView(floorInt(feet_.x), floorInt(y), floorInt(feet_.z));
}

float MovementSimulator::jumpPreventionMultiplier() const {
    if (!onGround_) {
        return 1.0f;
    }
    CollisionBox box = boundingBox();
    int32_t x = floorInt(feet_.x);
    int32_t z = floorInt(feet_.z);
    int32_t feetY = floorInt(box.minY);
    auto prevents = [&](const CollisionState *state) {
        return named(state, "honey") || named(state, "honey_block");
    };
    return prevents(blockView(x, feetY, z)) || prevents(blockView(x, feetY - 1, z)) ? HoneyJumpFactor : 1.0f;
}

bool MovementSimulator::canClimbOut(float boxBottom) const {
    CollisionBox box = boundingBox();
    float lift = velocity_.y + 0.6f;
    lift = lift - box.minY;
    lift = lift + boxBottom;
    CollisionBox probe = offset(box, {velocity_.x, lift, velocity_.z});
    if (anyCollision(probe)) {
        return false;
    }
    Fluid probed = fluidState(probe);
    return !probed.water && !probed.lava;
}

bool MovementSimulator::findSupportingBlock(const CollisionBox &area, std::array<int32_t, 3> &found) const {
    int32_t playerX = floorInt(feet_.x);
    int32_t playerY = floorInt(feet_.y);
    int32_t playerZ = floorInt(feet_.z);
    float centerX = playerX + 0.5f;
    float centerY = playerY + 0.5f;
    float centerZ = playerZ + 0.5f;
    float closest = FLT_MAX - 1.0f;
    bool any = false;
    std::vector<CollisionBox> boxes;
    BlockCollisions::Lookup neighbours = [this](int32_t x, int32_t y, int32_t z) {
        return cellState(x, y, z);
    };
    for (int32_t x = floorInt(area.minX) - 1; x <= floorInt(area.maxX) + 1; ++x) {
        for (int32_t z = floorInt(area.minZ) - 1; z <= floorInt(area.maxZ) + 1; ++z) {
            for (int32_t y = floorInt(area.minY) - 1; y <= floorInt(area.maxY) + 1; ++y) {
                const CollisionState *state = cellState(x, y, z);
                if (!state || named(state, "powder_snow")) {
                    continue;
                }
                boxes.clear();
                table_->boxes(*state, x, y, z, neighbours, boxes);
                bool intersects = false;
                for (const CollisionBox &box : boxes) {
                    intersects = intersects || area.intersects(box);
                }
                if (!intersects) {
                    continue;
                }
                float dx = x - centerX;
                float dy = y - centerY;
                float dz = z - centerZ;
                float distance = dx * dx + dy * dy + dz * dz;
                if (distance < closest) {
                    closest = distance;
                    found = {x, y, z};
                    any = true;
                }
            }
        }
    }
    return any;
}

}
