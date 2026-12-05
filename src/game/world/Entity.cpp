#include "solar/game/world/Entity.h"
#include "solar/game/world/PlayerState.h"

#include <cmath>

namespace solar {

float distance(const Vector3f &left, const Vector3f &right) {
    const float x = left.x - right.x;
    const float y = left.y - right.y;
    const float z = left.z - right.z;
    return std::sqrt(x * x + y * y + z * z);
}

bool Entity::isPlayer() const {
    return kind == EntityKind::Player;
}

Vector3f Entity::feetPosition() const {
    if (!isPlayer()) {
        return position;
    }
    return {position.x, position.y - kPlayerEyeHeight, position.z};
}

std::string_view toString(Dimension dimension) {
    switch (dimension) {
    case Dimension::Overworld:
        return "Overworld";
    case Dimension::Nether:
        return "Nether";
    case Dimension::End:
        return "End";
    }
    return "Unknown";
}

Dimension PlayerState::dimension() const {
    if (dimensionId == 1) {
        return Dimension::Nether;
    }
    if (dimensionId == 2) {
        return Dimension::End;
    }
    return Dimension::Overworld;
}

Vector3f PlayerState::feetPosition() const {
    return {position.x, position.y - kPlayerEyeHeight, position.z};
}

bool PlayerState::hasEffect(int effectId) const {
    return effects.find(effectId) != effects.end();
}

}
