#pragma once

#include <string>

namespace solar {
class ModuleContext;
std::string pathfindMovementConflict(ModuleContext &context, const std::string &controllerId = "pathfind");
}
