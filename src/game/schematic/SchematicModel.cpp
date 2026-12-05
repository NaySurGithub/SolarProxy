#include "solar/core/I18n.h"
#include "solar/game/schematic/Schematic.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace solar {
namespace {

constexpr int kMaximumBlocks = 250000;
constexpr int32_t kSectionSize = 64;
const std::string kAir = "minecraft:air";

bool upperHalf(const SchematicBlock &block) {
    for (const char *property : {"upper_block_bit", "head_piece_bit"}) {
        const Tag *value = block.states.get(property);
        if (value != nullptr && value->getType() == Tag::Type::Byte && value->asByte() != 0) {
            return true;
        }
    }
    return false;
}

double squaredDistanceToBox(const std::array<double, 3> &point, const SchematicPoint &center,
                            const SchematicPoint &size) {
    double total = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        const double delta = std::abs(point[axis] - center[axis]) - size[axis] / 2.0;
        if (delta > 0.0) {
            total += delta * delta;
        }
    }
    return total;
}

SchematicVec rotateVector(SchematicRotation rotation, int32_t x, int32_t y, int32_t z) {
    switch (static_cast<uint8_t>(rotation) & 3) {
    case 1:
        return {-z, y, x};
    case 2:
        return {-x, y, -z};
    case 3:
        return {z, y, -x};
    default:
        return {x, y, z};
    }
}

SchematicPoint blockOffset(SchematicRotation rotation) {
    switch (static_cast<uint8_t>(rotation) & 3) {
    case 1:
        return {1.0f, 0.0f, 0.0f};
    case 2:
        return {1.0f, 0.0f, 1.0f};
    case 3:
        return {0.0f, 0.0f, 1.0f};
    default:
        return {0.0f, 0.0f, 0.0f};
    }
}

}

void SchematicSection::renderBounds(SchematicPoint &center, SchematicPoint &size) const {
    if (blocks.empty()) {
        for (int axis = 0; axis < 3; ++axis) {
            center[axis] = static_cast<float>(position[axis] * kSectionSize) + kSectionSize / 2;
            size[axis] = 0.0f;
        }
        return;
    }
    auto lowest = blocks.front().position;
    auto highest = blocks.front().position;
    for (const auto &block : blocks) {
        for (int axis = 0; axis < 3; ++axis) {
            lowest[axis] = std::min(lowest[axis], block.position[axis]);
            highest[axis] = std::max(highest[axis], block.position[axis]);
        }
    }
    for (int axis = 0; axis < 3; ++axis) {
        size[axis] = static_cast<float>(highest[axis] - lowest[axis] + 1);
        center[axis] = static_cast<float>(lowest[axis]) + 0.5f * size[axis];
    }
}

SchematicModel::SchematicModel(SchematicVec dimensions) : size(dimensions) {
}

void SchematicModel::addBlock(SchematicBlock block) {
    if (block.name == kAir) {
        return;
    }
    if (count_ >= kMaximumBlocks) {
        throw std::runtime_error("decode schematic: structure has more than " + std::to_string(kMaximumBlocks) +
                                 " blocks");
    }
    const SchematicVec key{block.position[0] / kSectionSize, block.position[1] / kSectionSize,
                           block.position[2] / kSectionSize};
    auto &section = sections[key];
    section.position = key;
    section.blocks.push_back(std::move(block));
    ++count_;
}

void SchematicModel::orderSections() {
    int32_t variant = 0;
    for (auto &[position, section] : sections) {
        section.variant = variant++;
    }
}

int SchematicModel::blockCount() const {
    return count_;
}

std::vector<const SchematicSection *> SchematicModel::orderedSections() const {
    std::vector<const SchematicSection *> result;
    result.reserve(sections.size());
    for (const auto &[position, section] : sections) {
        result.push_back(&section);
    }
    return result;
}

std::vector<const SchematicSection *> SchematicModel::visibleSections(const std::array<double, 3> &local,
                                                                      double radius) const {
    if (radius <= 0.0) {
        return {};
    }
    std::vector<std::pair<double, const SchematicSection *>> candidates;
    for (const auto &[position, section] : sections) {
        SchematicPoint center{};
        SchematicPoint extent{};
        section.renderBounds(center, extent);
        const double distance = squaredDistanceToBox(local, center, extent);
        if (distance <= radius * radius) {
            candidates.emplace_back(distance, &section);
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
        if (left.first != right.first) {
            return left.first < right.first;
        }
        return left.second->variant < right.second->variant;
    });
    std::vector<const SchematicSection *> result;
    result.reserve(candidates.size());
    for (const auto &[distance, section] : candidates) {
        result.push_back(section);
    }
    return result;
}

std::vector<SchematicMaterial> SchematicModel::materials() const {
    std::map<std::pair<std::string, int16_t>, SchematicMaterial> counts;
    for (const auto &[position, section] : sections) {
        for (const auto &block : section.blocks) {
            if (upperHalf(block)) {
                continue;
            }
            const int amount = block.name.find("double_slab") != std::string::npos ? 2 : 1;
            auto &entry = counts[{block.name, 0}];
            entry.name = block.name;
            entry.stackSize = 64;
            entry.count += amount;
        }
    }
    std::vector<SchematicMaterial> result;
    result.reserve(counts.size());
    for (auto &[key, material] : counts) {
        result.push_back(std::move(material));
    }
    std::sort(result.begin(), result.end(), [](const SchematicMaterial &left, const SchematicMaterial &right) {
        if (left.count != right.count) {
            return left.count > right.count;
        }
        if (left.name != right.name) {
            return left.name < right.name;
        }
        return left.metadata < right.metadata;
    });
    return result;
}

const std::vector<std::string> &schematicRotationNames() {
    static const std::vector<std::string> names = {"0\xC2\xB0", "90\xC2\xB0", "180\xC2\xB0", "270\xC2\xB0"};
    return names;
}

const std::vector<std::string> &schematicAnchorNames() {
    static const std::vector<std::string> names = {
        SOLAR_TEXT("North-west corner"), SOLAR_TEXT("Bottom center"),     SOLAR_TEXT("Origin"),
        SOLAR_TEXT("North-east corner"), SOLAR_TEXT("South-west corner"), SOLAR_TEXT("South-east corner")};
    return names;
}

int rotationDegrees(SchematicRotation rotation) {
    return 90 * (static_cast<int>(rotation) & 3);
}

SchematicRotation rotateRight(SchematicRotation rotation) {
    return static_cast<SchematicRotation>((static_cast<uint8_t>(rotation) + 1) & 3);
}

SchematicRotation rotateLeft(SchematicRotation rotation) {
    return static_cast<SchematicRotation>((static_cast<uint8_t>(rotation) + 3) & 3);
}

SchematicVec anchorPosition(SchematicAnchor anchor, const SchematicVec &size) {
    const int32_t maxX = std::max(size[0] - 1, 0);
    const int32_t maxZ = std::max(size[2] - 1, 0);
    switch (anchor) {
    case SchematicAnchor::BottomCenter:
        return {maxX / 2, 0, maxZ / 2};
    case SchematicAnchor::NorthEast:
        return {maxX, 0, 0};
    case SchematicAnchor::SouthWest:
        return {0, 0, maxZ};
    case SchematicAnchor::SouthEast:
        return {maxX, 0, maxZ};
    default:
        return {0, 0, 0};
    }
}

SchematicPlacement SchematicPlacement::create(SchematicRotation rotation, SchematicAnchor anchor,
                                              const SchematicVec &target, const SchematicVec &size) {
    rotation = static_cast<SchematicRotation>(static_cast<uint8_t>(rotation) & 3);
    const auto offset = anchorPosition(anchor, size);
    const auto rotated = rotateVector(rotation, offset[0], offset[1], offset[2]);
    return {{target[0] - rotated[0], target[1] - rotated[1], target[2] - rotated[2]}, rotation, anchor};
}

SchematicVec SchematicPlacement::worldPosition(const SchematicVec &local) const {
    const auto rotated = rotateVector(rotation, local[0], local[1], local[2]);
    return {origin[0] + rotated[0], origin[1] + rotated[1], origin[2] + rotated[2]};
}

SchematicVec SchematicPlacement::anchorTarget(const SchematicVec &size) const {
    return worldPosition(anchorPosition(anchor, size));
}

std::array<double, 3> SchematicPlacement::localPosition(const std::array<double, 3> &world) const {
    const auto offset = blockOffset(rotation);
    const double dx = world[0] - origin[0] - offset[0];
    const double dy = world[1] - origin[1] - offset[1];
    const double dz = world[2] - origin[2] - offset[2];
    switch (static_cast<uint8_t>(rotation) & 3) {
    case 1:
        return {dz, dy, -dx};
    case 2:
        return {-dx, dy, -dz};
    case 3:
        return {-dz, dy, dx};
    default:
        return {dx, dy, dz};
    }
}

SchematicPoint SchematicPlacement::renderPosition(const SchematicPoint &local) const {
    SchematicPoint rotated{};
    switch (static_cast<uint8_t>(rotation) & 3) {
    case 1:
        rotated = {-local[2], local[1], local[0]};
        break;
    case 2:
        rotated = {-local[0], local[1], -local[2]};
        break;
    case 3:
        rotated = {local[2], local[1], -local[0]};
        break;
    default:
        rotated = local;
        break;
    }
    const auto offset = blockOffset(rotation);
    return {offset[0] + rotated[0] + static_cast<float>(origin[0]),
            offset[1] + rotated[1] + static_cast<float>(origin[1]),
            offset[2] + rotated[2] + static_cast<float>(origin[2])};
}

float SchematicPlacement::yaw() const {
    int degrees = rotationDegrees(rotation) + 180;
    if (degrees >= 360) {
        degrees -= 360;
    }
    return static_cast<float>(degrees);
}

}
