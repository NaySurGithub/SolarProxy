#include "solar/interface/module/ServerCamera.h"

#include "solar/interface/module/ModuleContext.h"

#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/CameraPresetsPacket.h"
#include "Protocol/Types/CameraPresets.h"

namespace solar {
namespace {

const std::string kFreePreset = "minecraft:free";
const std::string kSolarFreePreset = "solar:free";

bool exclusiveView(CameraOwner owner) {
    return owner == CameraOwner::FreeCam || owner == CameraOwner::Relog;
}

}

void ServerCamera::observe(const CameraPresetsPacket &packet) {
    presets_ = packet.mPresets;
    presetsKnown_ = true;
}

bool ServerCamera::observe(const CameraInstructionPacket &packet) {
    if (packet.mHasClear && packet.mClear) {
        set_.reset();
    }
    if (packet.mHasSetInstruction) {
        set_ = packet.mSetInstruction;
    }
    if (!packet.mHasSetInstruction && !(packet.mHasClear && packet.mClear)) {
        return false;
    }
    if (exclusiveView(owner_)) {
        return true;
    }
    owner_ = CameraOwner::None;
    return false;
}

int32_t ServerCamera::ensurePreset(ModuleContext &context, const std::string &identifier) {
    if (!presetsKnown_) {
        presets_ = standardCameraPresets();
        presetsKnown_ = true;
        CameraPresetsPacket packet;
        packet.mPresets = presets_;
        context.sendToPlayer(packet);
    }
    for (size_t index = 0; index < presets_.size(); ++index) {
        if (presets_[index].mIdentifier == identifier) {
            return static_cast<int32_t>(index);
        }
    }
    CameraPreset preset;
    preset.mIdentifier = identifier;
    if (identifier == kSolarFreePreset) {
        preset.mParentPreset = kFreePreset;
        preset.mHasPlayEffect = true;
        preset.mPlayEffect = true;
    }
    presets_.push_back(preset);
    CameraPresetsPacket packet;
    packet.mPresets = presets_;
    context.sendToPlayer(packet);
    return static_cast<int32_t>(presets_.size() - 1);
}

bool ServerCamera::serverActive() const {
    return set_.has_value();
}

bool ServerCamera::availableTo(CameraOwner owner) const {
    return owner != CameraOwner::None && owner >= owner_ && (!serverActive() || exclusiveView(owner));
}

bool ServerCamera::ownedBy(CameraOwner owner) const {
    return owner != CameraOwner::None && owner_ == owner;
}

bool ServerCamera::acquire(ModuleContext &context, CameraOwner owner) {
    if (!availableTo(owner)) {
        return false;
    }
    if (ownedBy(owner)) {
        return true;
    }
    const bool clearView = owner == CameraOwner::FreeCam && (owner_ != CameraOwner::None || serverActive());
    owner_ = owner;
    if (clearView) {
        clear(context);
    }
    return true;
}

bool ServerCamera::release(ModuleContext &context, CameraOwner owner) {
    if (!ownedBy(owner)) {
        return false;
    }
    owner_ = CameraOwner::None;
    restore(context);
    return true;
}

CameraSetInstruction ServerCamera::freeCamera(ModuleContext &context, const Vector3f &position,
                                              CameraTransition transition) {
    CameraSetInstruction set;
    set.mPresetRuntimeId = ensurePreset(context, kSolarFreePreset);
    set.mEase.mHasValue = true;
    set.mEase.mEaseType = transition.ease;
    set.mEase.mTime = transition.duration;
    set.mHasPos = true;
    set.mPos = position;
    return set;
}

bool ServerCamera::lookAt(ModuleContext &context, CameraOwner owner, const Vector3f &position, const Vector3f &target,
                          CameraTransition transition) {
    if (!ownedBy(owner)) {
        return false;
    }
    CameraInstructionPacket packet;
    packet.mHasSetInstruction = true;
    packet.mSetInstruction = freeCamera(context, position, transition);
    packet.mSetInstruction.mHasFacing = true;
    packet.mSetInstruction.mFacing = target;
    context.sendToPlayer(packet);
    return true;
}

bool ServerCamera::look(ModuleContext &context, CameraOwner owner, const Vector3f &position, float yaw, float pitch,
                        CameraTransition transition) {
    if (!ownedBy(owner)) {
        return false;
    }
    CameraInstructionPacket packet;
    packet.mHasSetInstruction = true;
    packet.mSetInstruction = freeCamera(context, position, transition);
    packet.mSetInstruction.mHasRot = true;
    packet.mSetInstruction.mRot = {pitch, yaw};
    context.sendToPlayer(packet);
    return true;
}

void ServerCamera::clear(ModuleContext &context) const {
    CameraInstructionPacket packet;
    packet.mHasClear = true;
    packet.mClear = true;
    context.sendToPlayer(packet);
}

void ServerCamera::restore(ModuleContext &context) const {
    CameraInstructionPacket camera;
    if (set_) {
        camera.mHasSetInstruction = true;
        camera.mSetInstruction = *set_;
    } else {
        camera.mHasClear = true;
        camera.mClear = true;
    }
    context.sendToPlayer(camera);
}

}
