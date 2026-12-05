#include "solar/game/world/Abilities.h"

#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"

#include "Protocol/Packets/UpdateAbilitiesPacket.h"

#include <algorithm>

namespace solar {

bool phaseVerticalAllowed(ModuleContext &context) {
    if (moduleEnabled(context, "fly") || moduleEnabled(context, "creative_fly")) return true;
    const auto &abilities = context.world().abilities();
    if (!abilities) return false;
    return std::any_of(abilities->mAbilityLayers.begin(), abilities->mAbilityLayers.end(), [](const AbilityLayer &layer) {
        return (layer.mAbilitiesSet & layer.mAbilityValues & (kAbilityMayFly | kAbilityFlying)) != 0;
    });
}

void applyAbilityOverrides(ModuleContext &context, PlayerAbilityData &data) {
    auto base = std::find_if(data.mAbilityLayers.begin(), data.mAbilityLayers.end(), [](const AbilityLayer &layer) {
        return layer.mLayerType == kBaseAbilityLayer;
    });
    if (base == data.mAbilityLayers.end()) {
        AbilityLayer layer;
        layer.mLayerType = kBaseAbilityLayer;
        layer.mFlySpeed = kBaseFlySpeed;
        layer.mVerticalFlySpeed = kBaseVerticalFlySpeed;
        layer.mWalkSpeed = kBaseWalkSpeed;
        data.mAbilityLayers.push_back(layer);
        base = std::prev(data.mAbilityLayers.end());
    }
    if (moduleEnabled(context, "fake_op")) {
        data.mPlayerPermission = kOperatorPermission;
        data.mCommandPermission = kOwnerCommandPermission;
        base->mAbilitiesSet |= kOperatorAbilities;
        base->mAbilityValues |= kOperatorAbilities;
    }
    if (moduleEnabled(context, "creative_fly")) {
        base->mAbilitiesSet |= kAbilityMayFly | kAbilityFlying;
        base->mAbilityValues |= kAbilityMayFly | kAbilityFlying;
    }
    if (moduleEnabled(context, "phase") && phaseVerticalAllowed(context)) {
        base->mAbilitiesSet |= kAbilityNoClip;
        base->mAbilityValues |= kAbilityNoClip;
    }
    if (moduleEnabled(context, "free_cam")) {
        base->mAbilitiesSet |= kAbilityMayFly | kAbilityFlying | kAbilityNoClip;
        base->mAbilityValues |= kAbilityMayFly | kAbilityFlying | kAbilityNoClip;
        const double horizontal = std::clamp(moduleNumber(context, "free_cam", "horizontal", 1.0), 0.1, 5.0);
        const double vertical = std::clamp(moduleNumber(context, "free_cam", "vertical", 1.0), 0.1, 2.0);
        base->mFlySpeed = static_cast<float>(kBaseFlySpeed * horizontal);
        base->mVerticalFlySpeed = static_cast<float>(kBaseVerticalFlySpeed * vertical);
    }
}

void updateAbilities(ModuleContext &context) {
    const auto &world = context.world();
    UpdateAbilitiesPacket packet;
    if (world.abilities()) {
        packet.mAbilities = *world.abilities();
    } else {
        packet.mAbilities.mUniqueActorId = world.player().uniqueId;
        AbilityLayer layer;
        layer.mLayerType = kBaseAbilityLayer;
        packet.mAbilities.mAbilityLayers.push_back(layer);
    }
    applyAbilityOverrides(context, packet.mAbilities);
    context.sendToPlayer(packet);
}

}
