#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/World.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace solar {
namespace {

constexpr int kGridSize = 18;
constexpr int kMaximumShaftDepth = 65;
constexpr int kChunksPerDraw = 4;
constexpr float kRenderDistance = 128.0f;
constexpr float kMarkerScale = 5.0f;
constexpr uint32_t kOpenColor = argb(255, 40, 40, 127);
constexpr uint32_t kCappedColor = argb(255, 145, 0, 127);
const std::string kMarkerText = "\xE2\x96\x88";
constexpr std::array<std::pair<int, int>, 4> kNeighbours = {{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};

struct Hole {
    int x = 0;
    int z = 0;
    int top = 0;
    int bottom = 0;
    bool capped = false;
};

using ColumnKey = std::pair<int, int>;
using Revisions = std::array<uint64_t, 5>;

bool passableName(const std::string &name) {
    if (name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air" ||
        name == "minecraft:leaves" || name == "minecraft:leaves2") {
        return true;
    }
    const std::string suffix = "_leaves";
    return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

class HoleScan {
public:
    HoleScan(const BlockWorld &blocks, int minimumY, int maximumY, std::unordered_map<uint32_t, bool> &cache)
        : blocks_(blocks), minimumY_(minimumY), maximumY_(maximumY), cache_(cache) {
    }

    std::vector<Hole> scan(int chunkX, int chunkZ, int depth) {
        std::vector<Hole> holes;
        std::array<std::array<std::optional<int>, kGridSize>, kGridSize> heights;
        for (int gx = 0; gx < kGridSize; ++gx) {
            for (int gz = 0; gz < kGridSize; ++gz) {
                heights[gx][gz] = columnTop(chunkX * 16 + gx - 1, chunkZ * 16 + gz - 1);
            }
        }
        for (int lx = 0; lx < 16; ++lx) {
            for (int lz = 0; lz < 16; ++lz) {
                const auto self = heights[lx + 1][lz + 1];
                if (!self) {
                    continue;
                }
                int lowestNeighbour = INT_MAX;
                bool complete = true;
                for (const auto &[dx, dz] : kNeighbours) {
                    const auto value = heights[lx + 1 + dx][lz + 1 + dz];
                    if (!value) {
                        complete = false;
                        break;
                    }
                    lowestNeighbour = std::min(lowestNeighbour, *value);
                }
                if (!complete) {
                    continue;
                }
                const int x = chunkX * 16 + lx;
                const int z = chunkZ * 16 + lz;
                const auto found = shaft(x, z, *self, lowestNeighbour, depth);
                if (found && depth <= found->top - found->bottom) {
                    holes.push_back(*found);
                }
            }
        }
        return holes;
    }

private:
    std::optional<bool> passableAt(int x, int y, int z) {
        if (y < minimumY_ || y > maximumY_) {
            return std::nullopt;
        }
        const auto lookup = blocks_.blockAt(x, y, z);
        if (lookup.result == BlockLookupResult::NotLoaded) {
            return std::nullopt;
        }
        if (!lookup.found()) {
            return false;
        }
        const auto cached = cache_.find(lookup.networkId);
        if (cached != cache_.end()) {
            return cached->second;
        }
        const bool passable = passableName(lookup.state->name);
        cache_.emplace(lookup.networkId, passable);
        return passable;
    }

    bool passable(int x, int y, int z) {
        return passableAt(x, y, z).value_or(false);
    }

    std::optional<int> columnTop(int x, int z) {
        for (int y = maximumY_; y >= minimumY_; --y) {
            const auto value = passableAt(x, y, z);
            if (value && !*value) {
                return y;
            }
        }
        return std::nullopt;
    }

    bool enclosed(int x, int z, int y) {
        for (const auto &[dx, dz] : kNeighbours) {
            if (passable(x + dx, y, z + dz)) {
                return false;
            }
        }
        return true;
    }

    int shaftTop(int x, int z, int start, int limit) {
        int top = start;
        for (int y = start + 1; y <= limit; ++y) {
            if (!passable(x, y, z) || !enclosed(x, z, y)) {
                return top;
            }
            top = y;
        }
        return top;
    }

    std::optional<Hole> cappedShaft(int x, int z, int y) {
        const int top = y - 1;
        if (!passable(x, top, z) || passable(x, y, z) || !enclosed(x, z, top)) {
            return std::nullopt;
        }
        int lowest = top;
        const int limit = std::max(y - kMaximumShaftDepth, minimumY_);
        for (int probe = y - 2; probe >= limit; --probe) {
            if (!passable(x, probe, z) || !enclosed(x, z, probe)) {
                break;
            }
            lowest = probe;
        }
        return Hole{x, z, top, lowest - 1, true};
    }

    std::optional<Hole> shaft(int x, int z, int self, int lowestNeighbour, int depth) {
        if (depth > lowestNeighbour - self) {
            return cappedShaft(x, z, self);
        }
        const int top = shaftTop(x, z, self, lowestNeighbour);
        if (top == self) {
            return std::nullopt;
        }
        return Hole{x, z, top, self, false};
    }

    const BlockWorld &blocks_;
    int minimumY_;
    int maximumY_;
    std::unordered_map<uint32_t, bool> &cache_;
};

class HoleEsp final : public Module {
public:
    HoleEsp()
        : Module({"hole_esp", "HoleESP", ModuleCategory::Visual,
                  "Highlights nearby enclosed shafts, including ones hidden under a block.", false, {"holes"}}),
          depth_(integer("depth", "Depth", 3, 3, 64)), radius_(integer("radius", "Radius", 64, 16, 256)),
          limit_(integer("limit", "Limit", 64, 8, 256)) {
        const auto gray = chat::gray();
        const auto gold = chat::code('6');
        setForm(gray + "HoleESP marks enclosed vertical shafts around you.\n" + gold + "Orange" + gray +
                    " shafts are capped by a block, so they are hidden from the surface.\n" + gray + gold + "Depth" +
                    gray + " is the minimum shaft height to report, " + gold + "Radius" + gray + " how far to look, " +
                    gold + "Limit" + gray + " how many of the closest to draw.",
                false);
    }

    void onEnable(ModuleContext &) override {
        reset();
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto &player = context.world().player();
        const auto &blocks = context.blocks();
        if (dimension_ != player.dimensionId || scannedDepth_ != depth_.value()) {
            reset();
            dimension_ = player.dimensionId;
            scannedDepth_ = depth_.value();
        }
        refresh(blocks, player.position, player.dimensionId);
        const float limit = static_cast<float>(radius_.value()) * static_cast<float>(radius_.value());
        std::vector<std::pair<float, Hole>> markers;
        for (const auto &[key, column] : columns_) {
            for (const auto &hole : column.holes) {
                const float dx = hole.x + 0.5f - player.position.x;
                const float dz = hole.z + 0.5f - player.position.z;
                if (dx * dx + dz * dz > limit) {
                    continue;
                }
                const float dy = hole.top + 0.5f - player.position.y;
                markers.push_back({dx * dx + dy * dy + dz * dz, hole});
            }
        }
        std::sort(markers.begin(), markers.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
        if (markers.size() > static_cast<size_t>(limit_.value())) {
            markers.resize(static_cast<size_t>(limit_.value()));
        }
        for (const auto &[distance, hole] : markers) {
            const auto key = std::to_string(hole.x) + "," + std::to_string(hole.top) + "," + std::to_string(hole.z);
            auto &marker = canvas.text(key, {hole.x + 0.5f, hole.top + 0.5f, hole.z + 0.5f}, kMarkerText,
                                       hole.capped ? kCappedColor : kOpenColor);
            marker.scale = kMarkerScale;
            marker.maxRenderDistance = kRenderDistance;
            marker.background = 0;
        }
    }

private:
    struct Column {
        Revisions revisions{};
        std::vector<Hole> holes;
    };

    void reset() {
        columns_.clear();
        passable_.clear();
        dimension_ = INT_MIN;
        scannedDepth_ = 0;
    }

    static Revisions revisionsAround(const BlockWorld &blocks, int chunkX, int chunkZ) {
        return {blocks.columnRevision(chunkX, chunkZ), blocks.columnRevision(chunkX - 1, chunkZ),
                blocks.columnRevision(chunkX + 1, chunkZ), blocks.columnRevision(chunkX, chunkZ - 1),
                blocks.columnRevision(chunkX, chunkZ + 1)};
    }

    void refresh(const BlockWorld &blocks, const Vector3f &position, int dimension) {
        const int centerX = static_cast<int>(std::floor(position.x)) >> 4;
        const int centerZ = static_cast<int>(std::floor(position.z)) >> 4;
        const int reach = radius_.value() / 16 + 1;
        for (auto column = columns_.begin(); column != columns_.end();) {
            const auto [chunkX, chunkZ] = column->first;
            const bool inRange = std::abs(chunkX - centerX) <= reach && std::abs(chunkZ - centerZ) <= reach;
            if (!inRange || blocks.columnRevision(chunkX, chunkZ) == 0) {
                column = columns_.erase(column);
            } else {
                ++column;
            }
        }
        std::vector<std::pair<int, ColumnKey>> stale;
        for (int chunkX = centerX - reach; chunkX <= centerX + reach; ++chunkX) {
            for (int chunkZ = centerZ - reach; chunkZ <= centerZ + reach; ++chunkZ) {
                if (blocks.columnRevision(chunkX, chunkZ) == 0) {
                    continue;
                }
                const auto found = columns_.find({chunkX, chunkZ});
                if (found == columns_.end() || found->second.revisions != revisionsAround(blocks, chunkX, chunkZ)) {
                    const int dx = chunkX - centerX;
                    const int dz = chunkZ - centerZ;
                    stale.push_back({dx * dx + dz * dz, {chunkX, chunkZ}});
                }
            }
        }
        std::sort(stale.begin(), stale.end());
        const auto range = blocks.heightRange(dimension);
        HoleScan scan(blocks, range.minimumY(), range.maximumY(), passable_);
        for (size_t index = 0; index < stale.size() && index < static_cast<size_t>(kChunksPerDraw); ++index) {
            const auto [chunkX, chunkZ] = stale[index].second;
            auto &column = columns_[{chunkX, chunkZ}];
            column.revisions = revisionsAround(blocks, chunkX, chunkZ);
            column.holes = scan.scan(chunkX, chunkZ, depth_.value());
        }
    }

    IntegerSetting &depth_;
    IntegerSetting &radius_;
    IntegerSetting &limit_;
    std::map<ColumnKey, Column> columns_;
    std::unordered_map<uint32_t, bool> passable_;
    int dimension_ = INT_MIN;
    int scannedDepth_ = 0;
};

SOLAR_MODULE(HoleEsp);

}
}
