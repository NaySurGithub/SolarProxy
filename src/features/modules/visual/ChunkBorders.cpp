#include "solar/core/ChatStyle.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/game/world/World.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace solar {
namespace {

constexpr uint32_t kBorderColor = argb(255, 210, 32, 235);
constexpr float kRenderDistance = 512.0f;
constexpr int32_t kNether = 1;
constexpr int32_t kEnd = 2;

std::pair<float, float> verticalRange(int32_t dimension) {
    switch (dimension) {
    case kNether:
        return {0.0f, 128.0f};
    case kEnd:
        return {0.0f, 256.0f};
    default:
        return {-64.0f, 320.0f};
    }
}

std::string pointKey(const Vector3f &point) {
    return std::to_string(point.x) + "," + std::to_string(point.y) + "," + std::to_string(point.z);
}

class ChunkBorders final : public Module {
public:
    ChunkBorders()
        : Module({"chunk_borders", "ChunkBorders", ModuleCategory::Visual,
                  "Renders the borders of the chunk you are standing in.", false, {"cb"}}),
          mode_(choice("mode", "Mode", {"current", "all"}, "current")) {
        const auto gray = chat::gray();
        const auto gold = chat::code('6');
        setForm(gray + "Chunk Borders displays the borders of Minecraft chunks.\n" + gray + "- " + gold + "Current" +
                    gray + ": Shows only your current chunk\n" + gray + "- " + gold + "All" + gray +
                    ": Shows a grid of all nearby chunks",
                false);
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        const auto &player = context.world().player();
        const int32_t centerX = static_cast<int32_t>(std::floor(player.position.x)) >> 4;
        const int32_t centerZ = static_cast<int32_t>(std::floor(player.position.z)) >> 4;
        const int32_t radius = mode_.value() == "all" ? 1 : 0;
        const auto [minY, maxY] = verticalRange(player.dimensionId);
        for (int32_t chunkX = centerX - radius; chunkX <= centerX + radius; ++chunkX) {
            for (int32_t chunkZ = centerZ - radius; chunkZ <= centerZ + radius; ++chunkZ) {
                const float x0 = static_cast<float>(chunkX * 16);
                const float z0 = static_cast<float>(chunkZ * 16);
                const float x1 = x0 + 16.0f;
                const float z1 = z0 + 16.0f;
                const Vector3f bottom[4] = {{x0, minY, z0}, {x1, minY, z0}, {x1, minY, z1}, {x0, minY, z1}};
                const Vector3f top[4] = {{x0, maxY, z0}, {x1, maxY, z0}, {x1, maxY, z1}, {x0, maxY, z1}};
                for (int index = 0; index < 4; ++index) {
                    const int next = (index + 1) % 4;
                    edge(canvas, bottom[index], bottom[next]);
                    edge(canvas, top[index], top[next]);
                    edge(canvas, bottom[index], top[index]);
                }
            }
        }
    }

private:
    static void edge(ShapeCanvas &canvas, Vector3f start, Vector3f end) {
        auto startKey = pointKey(start);
        auto endKey = pointKey(end);
        if (endKey < startKey) {
            std::swap(start, end);
            std::swap(startKey, endKey);
        }
        canvas.line(startKey + ":" + endKey, start, end, kBorderColor).maxRenderDistance = kRenderDistance;
    }

    ChoiceSetting &mode_;
};

SOLAR_MODULE(ChunkBorders);

}
}
