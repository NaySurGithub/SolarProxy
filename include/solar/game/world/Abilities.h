#pragma once

#include "solar/interface/module/ModuleContext.h"

#include "Protocol/Types/PlayerAbilityData.h"

#include <cstdint>

namespace solar {

inline constexpr uint16_t kBaseAbilityLayer = 1;
inline constexpr uint32_t kAbilityFlying = 1u << 9;
inline constexpr uint32_t kAbilityMayFly = 1u << 10;
inline constexpr uint32_t kAbilityNoClip = 1u << 17;
inline constexpr uint32_t kOperatorAbilities =
    (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 16);
inline constexpr uint8_t kOperatorPermission = 2;
inline constexpr uint8_t kOwnerCommandPermission = 4;
inline constexpr float kBaseFlySpeed = 0.05f;
inline constexpr float kBaseVerticalFlySpeed = 1.0f;
inline constexpr float kBaseWalkSpeed = 0.1f;

void applyAbilityOverrides(ModuleContext &context, PlayerAbilityData &data);
void updateAbilities(ModuleContext &context);
bool phaseVerticalAllowed(ModuleContext &context);

}
