#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/interface/module/ModuleRegistry.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace solar {
namespace {

constexpr float kEyeHeight = 1.62f;

bool water(const std::optional<std::string> &name) {
    return name && (*name == "minecraft:water" || *name == "minecraft:flowing_water");
}

class WaterWalk final : public Module {
public:
    WaterWalk() : Module({"water_walk", "WaterWalk", ModuleCategory::Movement, "walk on water"}) {
        onClientPacket<PlayerAuthInputPacket>([](PlayerAuthInputPacket &packet, PacketEvent &event) {
            apply(event.context(), packet);
        });
    }

private:
    static std::optional<double> surfaceY(ModuleContext &context, const Vector3f &feet) {
        const auto &blocks = context.blocks();
        const int x = static_cast<int>(std::floor(feet.x));
        const int z = static_cast<int>(std::floor(feet.z));
        const int baseY = static_cast<int>(std::floor(feet.y - 0.0001));
        for (int offset = 0; offset < 8; ++offset) {
            const auto name = blockNameAt(blocks, x, baseY + offset, z);
            if (!name) {
                return std::nullopt;
            }
            if (water(name)) {
                continue;
            }
            if (offset > 0 && airOrUnknownBlock(name)) {
                return static_cast<double>(baseY + offset);
            }
            break;
        }
        const int currentY = static_cast<int>(std::floor(feet.y));
        const auto current = blockNameAt(blocks, x, currentY, z);
        const auto below = blockNameAt(blocks, x, currentY - 1, z);
        if (current && below && airOrUnknownBlock(current) && water(below)) {
            return static_cast<double>(currentY);
        }
        return std::nullopt;
    }

    static void apply(ModuleContext &context, const PlayerAuthInputPacket &input) {
        if (moduleEnabled(context, "fly") || moduleEnabled(context, "jetpack") || moduleEnabled(context, "free_cam")) {
            return;
        }
        const Vector3f feet{input.mPosition.x, input.mPosition.y - kEyeHeight, input.mPosition.z};
        const auto surface = surfaceY(context, feet);
        if (!surface) {
            return;
        }
        const double difference = feet.y - *surface;
        if (difference > 0.15) {
            return;
        }
        double vertical = 0.0;
        if (difference < -0.0001) {
            vertical = std::max(0.08, std::min(0.3, -difference * 0.2));
        }
        setVelocity(context, {input.mDelta.x, static_cast<float>(vertical), input.mDelta.z});
    }
};

SOLAR_MODULE(WaterWalk);

}
}
