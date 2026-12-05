#pragma once

#include "solar/game/world/Combat.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleContext.h"
#include <chrono>

namespace solar {
class HudTarget {
public:
    using Clock = std::chrono::steady_clock;
    void reset(ModuleContext &context) {
        target_ = 0;
        lastHit_ = {};
        serial_ = context.automation().attackSerial;
    }
    void hit(const Entity &entity) {
        target_ = entity.runtimeId;
        lastHit_ = Clock::now();
    }
    Clock::time_point lastHit() const { return lastHit_; }
    const Entity *current(ModuleContext &context) {
        auto &automation = context.automation();
        if (automation.attackSerial != serial_) {
            serial_ = automation.attackSerial;
            if (!automation.attacks.empty()) {
                target_ = automation.attacks.back().target;
                lastHit_ = Clock::now();
            }
        }
        if (target_ == 0 || Clock::now() - lastHit_ > std::chrono::seconds(6)) {
            target_ = 0;
            return nullptr;
        }
        const auto *entity = context.world().entity(target_);
        if (!entity || (entity->health && *entity->health <= 0.0f)) {
            target_ = 0;
            return nullptr;
        }
        return entity;
    }
private:
    uint64_t target_ = 0;
    uint64_t serial_ = 0;
    Clock::time_point lastHit_{};
};
}
