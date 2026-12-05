#pragma once

#include "Protocol/Types/CameraTypes.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class CameraInstructionPacket;
class CameraPresetsPacket;

namespace solar {

class ModuleContext;

enum class CameraOwner { None, FreeLook, Pathfind, AimAssist, FreeCam, Relog };

struct CameraTransition {
    float duration = 0.05f;
    CameraEase ease = CameraEase::Linear;
};

class ServerCamera {
public:
    void observe(const CameraPresetsPacket &packet);
    bool observe(const CameraInstructionPacket &packet);

    bool serverActive() const;
    bool availableTo(CameraOwner owner) const;
    bool ownedBy(CameraOwner owner) const;
    bool acquire(ModuleContext &context, CameraOwner owner);
    bool release(ModuleContext &context, CameraOwner owner);

    bool lookAt(ModuleContext &context, CameraOwner owner, const Vector3f &position, const Vector3f &target,
                CameraTransition transition = {});
    bool look(ModuleContext &context, CameraOwner owner, const Vector3f &position, float yaw, float pitch,
              CameraTransition transition = {});

private:
    int32_t ensurePreset(ModuleContext &context, const std::string &identifier);
    CameraSetInstruction freeCamera(ModuleContext &context, const Vector3f &position, CameraTransition transition);
    void restore(ModuleContext &context) const;
    void clear(ModuleContext &context) const;

    std::vector<CameraPreset> presets_;
    bool presetsKnown_ = false;
    std::optional<CameraSetInstruction> set_;
    CameraOwner owner_ = CameraOwner::None;
};

}
