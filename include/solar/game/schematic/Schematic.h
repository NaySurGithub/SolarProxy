#pragma once

#include "Core/NBT/Tag.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace solar {

class ResourcePack;

using SchematicVec = std::array<int32_t, 3>;
using SchematicPoint = std::array<float, 3>;

struct SchematicBlock {
    SchematicVec position{};
    std::string name;
    Tag states = Tag::ofCompound();
    int32_t version = 0;
};

struct SchematicSection {
    SchematicVec position{};
    int32_t variant = 0;
    std::vector<SchematicBlock> blocks;

    void renderBounds(SchematicPoint &center, SchematicPoint &size) const;
};

struct SchematicMaterial {
    std::string name;
    int16_t metadata = 0;
    int count = 0;
    int stackSize = 0;
};

class SchematicModel {
public:
    explicit SchematicModel(SchematicVec size);

    void addBlock(SchematicBlock block);
    void orderSections();
    int blockCount() const;
    std::vector<const SchematicSection *> orderedSections() const;
    std::vector<const SchematicSection *> visibleSections(const std::array<double, 3> &local, double radius) const;
    std::vector<SchematicMaterial> materials() const;

    std::string identity;
    SchematicVec size{};
    std::map<SchematicVec, SchematicSection> sections;

private:
    int count_ = 0;
};

enum class SchematicRotation : uint8_t {
    None = 0,
    Quarter = 1,
    Half = 2,
    ThreeQuarters = 3
};

enum class SchematicAnchor : uint8_t {
    NorthWest = 0,
    BottomCenter = 1,
    Origin = 2,
    NorthEast = 3,
    SouthWest = 4,
    SouthEast = 5
};

const std::vector<std::string> &schematicRotationNames();
const std::vector<std::string> &schematicAnchorNames();
int rotationDegrees(SchematicRotation rotation);
SchematicRotation rotateRight(SchematicRotation rotation);
SchematicRotation rotateLeft(SchematicRotation rotation);
SchematicVec anchorPosition(SchematicAnchor anchor, const SchematicVec &size);

struct SchematicPlacement {
    SchematicVec origin{};
    SchematicRotation rotation = SchematicRotation::None;
    SchematicAnchor anchor = SchematicAnchor::NorthWest;

    static SchematicPlacement create(SchematicRotation rotation, SchematicAnchor anchor, const SchematicVec &target,
                                     const SchematicVec &size);
    SchematicVec worldPosition(const SchematicVec &local) const;
    SchematicVec anchorTarget(const SchematicVec &size) const;
    std::array<double, 3> localPosition(const std::array<double, 3> &world) const;
    SchematicPoint renderPosition(const SchematicPoint &local) const;
    float yaw() const;
};

struct LoadedSchematic {
    std::shared_ptr<const SchematicModel> model;
    std::shared_ptr<const ResourcePack> pack;
};

std::shared_ptr<SchematicModel> decodeSchematic(const std::string &data, bool legacyGrass);
std::shared_ptr<const LoadedSchematic> buildSchematic(const std::string &data, bool legacyGrass);

}
