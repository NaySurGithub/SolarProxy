#include "solar/game/pathfinding/PathfindSafety.h"

#include "solar/interface/module/ModuleHost.h"

#include <algorithm>
#include <array>

namespace solar {

std::string pathfindMovementConflict(ModuleContext &context, const std::string &controllerId) {
    auto *host = context.moduleHost();
    if (!host) {
        return {};
    }
    constexpr std::array<const char *, 7> otherControllers = {"free_cam",      "auto_mine", "tp_mine",    "tp_aura",
                                                              "infinite_aura", "blink",     "auto_rocket"};
    for (const auto *module : host->modules()) {
        const auto &info = module->info();
        if (info.id == controllerId || !host->isEnabled(*module)) {
            continue;
        }
        if (info.category == ModuleCategory::Movement ||
            std::find(otherControllers.begin(), otherControllers.end(), info.id) != otherControllers.end()) {
            return info.name;
        }
    }
    return {};
}

}
