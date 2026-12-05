#pragma once

#include "solar/interface/module/HudChannel.h"
#include "solar/interface/module/ServerCamera.h"

#include <chrono>
#include <cstdint>
#include <array>
#include <deque>
#include <string>

namespace solar {

struct AttackRecord {
    uint64_t serial = 0;
    uint64_t target = 0;
    int slot = 0;
};

struct CritAttack {
    uint64_t target = 0;
    int64_t tick = 0;
    bool jumped = false;
    int64_t jumpTick = 0;
    uint8_t airTicks = 0;
};

struct MaceDamageRun {
    bool active = false;
    uint64_t target = 0;
    std::array<double, 3> origin{};
    std::array<double, 3> current{};
    double rise = 0.0;
    int phase = 0;
    int64_t lastTick = 0;
    std::chrono::steady_clock::time_point nextStep{};
};

struct FreeCamBody {
    bool active = false;
    std::array<float, 3> origin{};
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool moveRequested = false;
    std::array<float, 3> move{};
};

struct Notification {
    std::string title;
    std::string text;
    std::chrono::steady_clock::time_point shownAt{};
};

struct Automation {
    bool blinking = false;
    int fakeLagDelayMs = 0;
    bool eating = false;
    uint64_t combatTarget = 0;
    std::chrono::steady_clock::time_point combatTargetSince{};
    int64_t oomphTick = 0;
    const void *disablerJumpInput = nullptr;
    uint64_t backtrackRequest = 0;
    std::deque<std::chrono::steady_clock::time_point> clicks;
    std::deque<std::chrono::steady_clock::time_point> manualClicks;
    uint64_t attackSerial = 0;
    std::deque<AttackRecord> attacks;
    std::chrono::steady_clock::time_point lastPlace{};
    std::string explosiveOwner;
    std::chrono::steady_clock::time_point explosiveLeaseUntil{};
    std::deque<CritAttack> critAttacks;
    MaceDamageRun maceDamage;
    FreeCamBody freeCam;
    HudChannel hud;
    ServerCamera camera;
    std::deque<Notification> notifications;
};

}
