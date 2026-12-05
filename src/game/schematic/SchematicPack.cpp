#include "solar/game/schematic/Schematic.h"

#include "solar/core/Hash.h"
#include "solar/core/Identifiers.h"
#include "solar/core/JsonWriter.h"
#include "solar/game/pathfinding/BlockCollisions.h"
#include "solar/network/packs/ResourcePack.h"
#include "solar/network/packs/ZipArchive.h"

#include "Core/Json/Json.h"
#include "Protocol/BlockStateHasher.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace solar::resources {
extern const unsigned char kSchematicCatalog[];
extern const std::size_t kSchematicCatalogSize;
extern const unsigned char kSchematicAtlas[];
extern const std::size_t kSchematicAtlasSize;
extern const unsigned char kSchematicMaterial[];
extern const std::size_t kSchematicMaterialSize;
extern const unsigned char kSchematicAtlasOpacity[];
extern const std::size_t kSchematicAtlasOpacitySize;
}

namespace solar {
namespace {

const std::string kEntityType = "solar:schematic_section";
constexpr size_t kMaximumPackSections = 4096;
const std::string kRenderControllerId = "controller.render.solar.schematic";
const std::string kGeometryPrefix = "geometry.solar.schematic.";
const std::string kTextureReference = "textures/entity/solar/schematic";
const std::string kMaterialReference = "solar_schematic";
constexpr double kCubeInflate = -0.02;
constexpr int kAtlasCellSize = 16;
const std::string kNamespaceOid = "6ba7b812-9dad-11d1-80b4-00c04fd430c8";
const std::array<const char *, 6> kFaceNames = {"down", "up", "north", "south", "west", "east"};
const std::array<int, 4> kHorizontalRing = {2, 5, 3, 4};
const std::array<std::array<int, 3>, 6> kFaceOffsets = {{{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}}};

using Faces = std::array<int, 6>;

struct Catalog {
    int width = 0;
    int height = 0;
    std::unordered_map<std::string, Faces> blocks;
    std::vector<bool> opaque;

    int columns() const {
        return width / kAtlasCellSize;
    }

    bool opaqueCell(int cell) const {
        return cell >= 0 && cell < static_cast<int>(opaque.size()) && opaque[static_cast<size_t>(cell)];
    }
};

const Catalog &catalog() {
    static const Catalog loaded = [] {
        const std::string raw(reinterpret_cast<const char *>(resources::kSchematicCatalog),
                              resources::kSchematicCatalogSize);
        const auto root = json::parse(raw);
        if (root == nullptr || root->mType != json::Value::Type::Object) {
            throw std::runtime_error("decode embedded block texture catalog: invalid document");
        }
        Catalog result;
        result.width = static_cast<int>(root->mObject.at("width")->mNumber);
        result.height = static_cast<int>(root->mObject.at("height")->mNumber);
        if (result.width < kAtlasCellSize || result.height < kAtlasCellSize) {
            throw std::runtime_error("model has invalid texture dimensions");
        }
        for (const auto &[name, faces] : root->mObject.at("blocks")->mObject) {
            Faces cells{};
            for (size_t face = 0; face < cells.size() && face < faces->mArray.size(); ++face) {
                cells[face] = static_cast<int>(faces->mArray[face]->mNumber);
            }
            result.blocks.emplace(name, cells);
        }
        for (size_t index = 0; index < resources::kSchematicAtlasOpacitySize; ++index) {
            result.opaque.push_back(resources::kSchematicAtlasOpacity[index] == '1');
        }
        return result;
    }();
    return loaded;
}

std::optional<int64_t> integerValue(const Tag *tag) {
    if (tag == nullptr) {
        return std::nullopt;
    }
    switch (tag->getType()) {
    case Tag::Type::Byte:
        return tag->asByte();
    case Tag::Type::Short:
        return tag->asShort();
    case Tag::Type::Int:
        return tag->asInt();
    case Tag::Type::Long:
        return tag->asLong();
    default:
        return std::nullopt;
    }
}

std::optional<int> faceByName(const std::string &name) {
    for (size_t index = 0; index < kFaceNames.size(); ++index) {
        if (name == kFaceNames[index]) {
            return static_cast<int>(index);
        }
    }
    return std::nullopt;
}

int ringIndex(int face) {
    for (size_t index = 0; index < kHorizontalRing.size(); ++index) {
        if (kHorizontalRing[index] == face) {
            return static_cast<int>(index);
        }
    }
    return 0;
}

std::optional<int> catalogFront(const Faces &faces) {
    for (const int face : kHorizontalRing) {
        bool unique = true;
        for (const int other : kHorizontalRing) {
            if (other != face && faces[static_cast<size_t>(other)] == faces[static_cast<size_t>(face)]) {
                unique = false;
                break;
            }
        }
        if (unique) {
            return face;
        }
    }
    return std::nullopt;
}

std::optional<int> stateFront(const SchematicBlock &block) {
    if (const Tag *direction = block.states.get("minecraft:cardinal_direction");
        direction != nullptr && direction->getType() == Tag::Type::String) {
        return faceByName(direction->asString());
    }
    if (const Tag *direction = block.states.get("minecraft:facing_direction");
        direction != nullptr && direction->getType() == Tag::Type::String) {
        const auto face = faceByName(direction->asString());
        if (face && *face >= 2) {
            return face;
        }
        return std::nullopt;
    }
    if (const auto value = integerValue(block.states.get("facing_direction")); value && *value >= 2 && *value <= 5) {
        return static_cast<int>(*value);
    }
    if (const auto value = integerValue(block.states.get("direction"))) {
        const std::array<int, 4> faces = {3, 4, 2, 5};
        return faces[static_cast<size_t>(*value & 3)];
    }
    return std::nullopt;
}

Faces orientFaces(const Faces &faces, const SchematicBlock &block) {
    if (const Tag *axis = block.states.get("pillar_axis"); axis != nullptr && axis->getType() == Tag::Type::String) {
        if (axis->asString() == "x") {
            return {faces[2], faces[3], faces[2], faces[3], faces[0], faces[1]};
        }
        if (axis->asString() == "z") {
            return {faces[2], faces[3], faces[0], faces[1], faces[4], faces[5]};
        }
        return faces;
    }
    const auto front = catalogFront(faces);
    if (!front) {
        return faces;
    }
    const auto target = stateFront(block);
    if (!target) {
        return faces;
    }
    const int steps = (ringIndex(*target) - ringIndex(*front) + 4) % 4;
    Faces out{};
    out[0] = faces[0];
    out[1] = faces[1];
    for (size_t index = 0; index < kHorizontalRing.size(); ++index) {
        out[static_cast<size_t>(kHorizontalRing[(index + static_cast<size_t>(steps)) % 4])] =
            faces[static_cast<size_t>(kHorizontalRing[index])];
    }
    return out;
}

std::optional<Faces> blockFaces(const SchematicBlock &block) {
    const auto &data = catalog();
    const std::string prefix = "minecraft:";
    auto name = block.name.compare(0, prefix.size(), prefix) == 0 ? block.name.substr(prefix.size()) : block.name;
    auto found = data.blocks.find(name);
    if (found == data.blocks.end() && name.compare(0, 4, "lit_") == 0) {
        found = data.blocks.find(name.substr(4));
    }
    if (found == data.blocks.end()) {
        return std::nullopt;
    }
    return orientFaces(found->second, block);
}

struct Box {
    double minX = 0.0;
    double minY = 0.0;
    double minZ = 0.0;
    double maxX = 1.0;
    double maxY = 1.0;
    double maxZ = 1.0;

    bool operator==(const Box &other) const {
        return minX == other.minX && minY == other.minY && minZ == other.minZ && maxX == other.maxX &&
               maxY == other.maxY && maxZ == other.maxZ;
    }
};

struct Shape {
    std::vector<Box> boxes;
    bool full = true;
};

class BlockShapes {
public:
    explicit BlockShapes(const SchematicModel &model) {
        const auto &table = BlockCollisions::shared();
        for (const auto &[position, section] : model.sections) {
            for (const auto &block : section.blocks) {
                const SchematicVec key = block.position;
                blocks_.emplace(key, &block);
                const auto hash = static_cast<uint32_t>(BlockStateHasher::hash(block.name, block.states));
                if (const auto *state = table.find(hash)) {
                    collisions_.emplace(key, state);
                }
            }
        }
    }

    const SchematicBlock *block(const SchematicVec &position) const {
        const auto found = blocks_.find(position);
        return found == blocks_.end() ? nullptr : found->second;
    }

    const Shape &shape(const SchematicVec &position) {
        if (const auto found = shapes_.find(position); found != shapes_.end()) {
            return found->second;
        }
        Shape shape;
        shape.boxes = {Box{}};
        shape.full = true;
        const auto collision = collisions_.find(position);
        if (collision != collisions_.end()) {
            std::vector<CollisionBox> raw;
            const auto lookup = [this](int32_t x, int32_t y, int32_t z) -> const CollisionState * {
                const auto found = collisions_.find(SchematicVec{x, y, z});
                return found == collisions_.end() ? nullptr : found->second;
            };
            BlockCollisions::shared().boxes(*collision->second, position[0], position[1], position[2], lookup, raw);
            std::vector<Box> clamped;
            for (const auto &box : raw) {
                Box local{box.minX - position[0], box.minY - position[1], box.minZ - position[2],
                          box.maxX - position[0], box.maxY - position[1], box.maxZ - position[2]};
                local.minX = std::clamp(local.minX, 0.0, 1.0);
                local.minY = std::clamp(local.minY, 0.0, 1.0);
                local.minZ = std::clamp(local.minZ, 0.0, 1.0);
                local.maxX = std::clamp(local.maxX, 0.0, 1.0);
                local.maxY = std::clamp(local.maxY, 0.0, 1.0);
                local.maxZ = std::clamp(local.maxZ, 0.0, 1.0);
                if (local.maxX <= local.minX || local.maxY <= local.minY || local.maxZ <= local.minZ) {
                    continue;
                }
                clamped.push_back(local);
            }
            if (!clamped.empty()) {
                shape.full = clamped.size() == 1 && clamped.front() == Box{};
                shape.boxes = std::move(clamped);
            }
        }
        return shapes_.emplace(position, std::move(shape)).first->second;
    }

    bool hiddenByNeighbour(const SchematicVec &position, int face) {
        const auto &offset = kFaceOffsets[static_cast<size_t>(face)];
        const SchematicVec neighbour{position[0] + offset[0], position[1] + offset[1], position[2] + offset[2]};
        const auto *other = block(neighbour);
        if (other == nullptr || !shape(neighbour).full) {
            return false;
        }
        const auto faces = blockFaces(*other);
        if (!faces) {
            return false;
        }
        return catalog().opaqueCell((*faces)[static_cast<size_t>(face ^ 1)]);
    }

private:
    std::map<SchematicVec, const SchematicBlock *> blocks_;
    std::map<SchematicVec, const CollisionState *> collisions_;
    std::map<SchematicVec, Shape> shapes_;
};

std::unique_ptr<json::Value> numbers(std::initializer_list<double> values) {
    auto array = json::Value::ofArray();
    for (const double value : values) {
        array->push(json::Value::ofNumber(value));
    }
    return array;
}

std::unique_ptr<json::Value> faceUv(int cell, int face, const Box &box) {
    const int columns = catalog().columns();
    const int column = cell % columns;
    const int row = cell / columns;
    double u = 0.0;
    double v = 0.0;
    double du = 0.0;
    double dv = 0.0;
    switch (face) {
    case 0:
    case 1:
        u = box.minX;
        v = box.minZ;
        du = box.maxX - box.minX;
        dv = box.maxZ - box.minZ;
        break;
    case 2:
    case 3:
        u = box.minX;
        v = 1.0 - box.maxY;
        du = box.maxX - box.minX;
        dv = box.maxY - box.minY;
        break;
    default:
        u = box.minZ;
        v = 1.0 - box.maxY;
        du = box.maxZ - box.minZ;
        dv = box.maxY - box.minY;
        break;
    }
    auto uv = json::Value::ofObject();
    uv->set("uv", numbers({static_cast<double>(kAtlasCellSize * column) + u * kAtlasCellSize,
                           static_cast<double>(kAtlasCellSize * row) + v * kAtlasCellSize}));
    uv->set("uv_size", numbers({du * kAtlasCellSize, dv * kAtlasCellSize}));
    return uv;
}

std::unique_ptr<json::Value> ghostCube(std::unique_ptr<json::Value> uv, const SchematicPoint &relative,
                                       const Box &box) {
    auto cube = json::Value::ofObject();
    cube->set("origin", numbers({static_cast<double>(-(16.0f * relative[0] + 16.0f)) + (1.0 - box.maxX) * 16.0,
                                 static_cast<double>(16.0f * relative[1]) + box.minY * 16.0,
                                 static_cast<double>(16.0f * relative[2]) + box.minZ * 16.0}));
    cube->set("size", numbers({(box.maxX - box.minX) * 16.0, (box.maxY - box.minY) * 16.0,
                               (box.maxZ - box.minZ) * 16.0}));
    cube->set("inflate", json::Value::ofNumber(kCubeInflate));
    cube->set("uv", std::move(uv));
    return cube;
}

std::string layerBoneName(int32_t y) {
    return "layer_" + std::to_string(y);
}

std::string sectionGeometryId(int32_t variant) {
    return kGeometryPrefix + std::to_string(variant);
}

std::string packGeometry(const std::vector<const SchematicSection *> &sections, BlockShapes &shapes) {
    const auto &data = catalog();
    auto geometries = json::Value::ofArray();
    for (const auto *section : sections) {
        SchematicPoint center{};
        SchematicPoint size{};
        section->renderBounds(center, size);
        std::map<int32_t, std::unique_ptr<json::Value>> layers;
        for (const auto &block : section->blocks) {
            const auto faces = blockFaces(block);
            if (!faces) {
                continue;
            }
            const SchematicPoint relative{static_cast<float>(block.position[0]) - center[0],
                                          static_cast<float>(block.position[1]) - center[1],
                                          static_cast<float>(block.position[2]) - center[2]};
            const auto shape = shapes.shape(block.position);
            for (const auto &box : shape.boxes) {
                auto uv = json::Value::ofObject();
                for (int face = 0; face < 6; ++face) {
                    if (shape.full && shapes.hiddenByNeighbour(block.position, face)) {
                        continue;
                    }
                    uv->set(kFaceNames[static_cast<size_t>(face)],
                            faceUv((*faces)[static_cast<size_t>(face)], face, box));
                }
                if (uv->mKeys.empty()) {
                    continue;
                }
                auto &layer = layers[block.position[1]];
                if (!layer) {
                    layer = json::Value::ofArray();
                }
                layer->push(ghostCube(std::move(uv), relative, box));
            }
        }
        auto bones = json::Value::ofArray();
        for (auto &[y, cubes] : layers) {
            auto bone = json::Value::ofObject();
            bone->set("name", json::Value::ofString(layerBoneName(y)));
            bone->set("pivot", numbers({0.0, 0.0, 0.0}));
            bone->set("cubes", std::move(cubes));
            bones->push(std::move(bone));
        }
        auto description = json::Value::ofObject();
        description->set("identifier", json::Value::ofString(sectionGeometryId(section->variant)));
        description->set("texture_width", json::Value::ofInteger(data.width));
        description->set("texture_height", json::Value::ofInteger(data.height));
        description->set("visible_bounds_width", json::Value::ofNumber(std::max(size[0], size[2]) + 2.0f));
        description->set("visible_bounds_height", json::Value::ofNumber(size[1] + 2.0f));
        description->set("visible_bounds_offset", numbers({0.0, 0.0, 0.0}));
        auto geometry = json::Value::ofObject();
        geometry->set("description", std::move(description));
        geometry->set("bones", std::move(bones));
        geometries->push(std::move(geometry));
    }
    auto root = json::Value::ofObject();
    root->set("format_version", json::Value::ofString("1.21.0"));
    root->set("minecraft:geometry", std::move(geometries));
    return json_writer::write(*root);
}

std::string packClientEntity(const std::vector<const SchematicSection *> &sections) {
    auto geometry = json::Value::ofObject();
    for (const auto *section : sections) {
        geometry->set("section_" + std::to_string(section->variant),
                      json::Value::ofString(sectionGeometryId(section->variant)));
    }
    auto materials = json::Value::ofObject();
    materials->set("default", json::Value::ofString(kMaterialReference));
    auto textures = json::Value::ofObject();
    textures->set("default", json::Value::ofString(kTextureReference));
    auto controllers = json::Value::ofArray();
    controllers->push(json::Value::ofString(kRenderControllerId));
    auto description = json::Value::ofObject();
    description->set("identifier", json::Value::ofString(kEntityType));
    description->set("materials", std::move(materials));
    description->set("textures", std::move(textures));
    description->set("geometry", std::move(geometry));
    description->set("render_controllers", std::move(controllers));
    auto entity = json::Value::ofObject();
    entity->set("description", std::move(description));
    auto root = json::Value::ofObject();
    root->set("format_version", json::Value::ofString("1.10.0"));
    root->set("minecraft:client_entity", std::move(entity));
    return json_writer::write(*root);
}

std::string packRenderController(const std::vector<const SchematicSection *> &sections) {
    auto names = json::Value::ofArray();
    std::set<int32_t> layers;
    for (const auto *section : sections) {
        names->push(json::Value::ofString("Geometry.section_" + std::to_string(section->variant)));
        for (const auto &block : section->blocks) {
            layers.insert(block.position[1]);
        }
    }
    auto visibility = json::Value::ofArray();
    for (const int32_t y : layers) {
        const auto value = std::to_string(y);
        const auto expression = "query.skin_id == 0 || (query.skin_id == 1 && query.mark_variant == " + value +
                                ") || (query.skin_id == 2 && query.mark_variant >= " + value + ")";
        auto entry = json::Value::ofObject();
        entry->set(layerBoneName(y), json::Value::ofString(expression));
        entry->set(layerBoneName(y) + "_detail_*", json::Value::ofString(expression));
        visibility->push(std::move(entry));
    }
    auto arrays = json::Value::ofObject();
    auto geometries = json::Value::ofObject();
    geometries->set("Array.sections", std::move(names));
    arrays->set("geometries", std::move(geometries));
    auto material = json::Value::ofObject();
    material->set("*", json::Value::ofString("Material.default"));
    auto materials = json::Value::ofArray();
    materials->push(std::move(material));
    auto textures = json::Value::ofArray();
    textures->push(json::Value::ofString("Texture.default"));
    auto controller = json::Value::ofObject();
    controller->set("arrays", std::move(arrays));
    controller->set("geometry", json::Value::ofString("Array.sections[query.variant]"));
    controller->set("materials", std::move(materials));
    controller->set("textures", std::move(textures));
    controller->set("part_visibility", std::move(visibility));
    auto controllers = json::Value::ofObject();
    controllers->set(kRenderControllerId, std::move(controller));
    auto root = json::Value::ofObject();
    root->set("format_version", json::Value::ofString("1.8.0"));
    root->set("render_controllers", std::move(controllers));
    return json_writer::write(*root);
}

std::string packManifest(const std::map<std::string, std::string> &files) {
    std::string digestInput;
    for (const auto &[name, content] : files) {
        digestInput += name;
        digestInput += '\0';
        digestInput += content;
    }
    const auto sum = hash::sha256(digestInput);
    const auto header = nameUuid(kNamespaceOid, sum);
    const auto module = nameUuid(header, "resources");
    const auto version = [&sum] {
        return numbers({1.0, static_cast<double>(static_cast<uint8_t>(sum[0])),
                        static_cast<double>(static_cast<uint8_t>(sum[1]))});
    };
    auto headerObject = json::Value::ofObject();
    headerObject->set("name", json::Value::ofString("Solar Schematic"));
    headerObject->set("description", json::Value::ofString("Generated building-guide renderer"));
    headerObject->set("uuid", json::Value::ofString(header));
    headerObject->set("version", version());
    headerObject->set("min_engine_version", numbers({1.0, 21.0, 0.0}));
    auto moduleObject = json::Value::ofObject();
    moduleObject->set("type", json::Value::ofString("resources"));
    moduleObject->set("uuid", json::Value::ofString(module));
    moduleObject->set("version", version());
    auto modules = json::Value::ofArray();
    modules->push(std::move(moduleObject));
    auto root = json::Value::ofObject();
    root->set("format_version", json::Value::ofInteger(2));
    root->set("header", std::move(headerObject));
    root->set("modules", std::move(modules));
    return json_writer::write(*root);
}

std::string buildArchive(const SchematicModel &model) {
    if (model.sections.empty()) {
        throw std::runtime_error("build schematic resource pack: schematic has no visible blocks");
    }
    if (model.sections.size() > kMaximumPackSections) {
        throw std::runtime_error("build schematic resource pack: " + std::to_string(model.sections.size()) +
                                 " sections exceed the limit of " + std::to_string(kMaximumPackSections));
    }
    const auto sections = model.orderedSections();
    BlockShapes shapes(model);
    std::map<std::string, std::string> files;
    files["entity/solar.schematic_section.entity.json"] = packClientEntity(sections);
    files["materials/entity.material"] =
        std::string(reinterpret_cast<const char *>(resources::kSchematicMaterial), resources::kSchematicMaterialSize);
    files["models/entity/solar.schematic_sections.json"] = packGeometry(sections, shapes);
    files["render_controllers/solar.schematic.render.json"] = packRenderController(sections);
    files[kTextureReference + ".png"] =
        std::string(reinterpret_cast<const char *>(resources::kSchematicAtlas), resources::kSchematicAtlasSize);
    auto manifest = packManifest(files);
    files["manifest.json"] = std::move(manifest);
    ZipWriter writer;
    for (const auto &[name, content] : files) {
        writer.add(name, content);
    }
    return writer.finish();
}

}

std::shared_ptr<const LoadedSchematic> buildSchematic(const std::string &data, bool legacyGrass) {
    auto model = decodeSchematic(data, legacyGrass);
    auto pack = ResourcePack::fromArchive(buildArchive(*model));
    if (!pack) {
        throw std::runtime_error("read generated schematic resource pack");
    }
    auto loaded = std::make_shared<LoadedSchematic>();
    loaded->model = std::move(model);
    loaded->pack = std::move(pack);
    return loaded;
}

}
