#pragma once

#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Entity.h"
#include "solar/interface/module/ModuleContext.h"

#include "Core/Math/Vector3f.h"

#include <functional>
#include <optional>
#include <string>

namespace solar {

std::optional<BlockPos> placementBeside(ModuleContext &context, const Entity &target,
                                        const std::function<bool(const BlockPos &)> &accept = {});
bool clickBlockWith(ModuleContext &context, int slot, const BlockPos &block, int face, const Vector3f &clicked);
std::optional<int> usableItemSlot(ModuleContext &context, const std::string &identifier, bool fromInventory);

}
