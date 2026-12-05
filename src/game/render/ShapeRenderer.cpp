#include "solar/game/render/ShapeRenderer.h"

#include "solar/interface/module/ModuleContext.h"

#include "Protocol/Packets/PrimitiveShapesPacket.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace solar {
namespace {

constexpr uint64_t kFirstShapeId = 0x534f4c4152000000ULL;
constexpr size_t kBatchSize = 64;
constexpr int kAttachedResends = 3;
constexpr std::chrono::seconds kAttachedResendDelay{1};

DebugShapeType debugType(ShapeKind kind) {
    switch (kind) {
    case ShapeKind::Box:
        return DebugShapeType::Box;
    case ShapeKind::Text:
        return DebugShapeType::Text;
    case ShapeKind::Sphere:
        return DebugShapeType::Sphere;
    case ShapeKind::Circle:
        return DebugShapeType::Circle;
    case ShapeKind::Arrow:
        return DebugShapeType::Arrow;
    case ShapeKind::Line:
        break;
    }
    return DebugShapeType::Line;
}

DebugShapeData encode(uint64_t id, const Shape &shape) {
    DebugShapeData data;
    data.mId = id;
    data.mHasType = true;
    data.mType = debugType(shape.kind);
    data.mHasPosition = true;
    data.mPosition = shape.position;
    data.mHasScale = true;
    data.mScale = shape.scale;
    data.mHasRotation = shape.rotation.has_value();
    data.mRotation = shape.rotation.value_or(Vector3f{});
    data.mHasTotalTimeLeft = true;
    data.mTotalTimeLeft = 0.0f;
    data.mHasMaximumRenderDistance = shape.maxRenderDistance.has_value();
    data.mMaximumRenderDistance = shape.maxRenderDistance.value_or(0.0f);
    data.mHasColor = true;
    data.mColor = shape.color;
    data.mHasDimension = true;
    data.mDimension = shape.dimension;
    data.mHasAttachedToActorId = shape.attachedTo.has_value();
    data.mAttachedToActorId = static_cast<uint64_t>(shape.attachedTo.value_or(0));
    switch (shape.kind) {
    case ShapeKind::Line:
        data.mLineEndPosition = shape.end;
        break;
    case ShapeKind::Arrow:
        data.mHasArrowEndPosition = true;
        data.mArrowEndPosition = shape.end;
        break;
    case ShapeKind::Box:
        data.mBoxBounds = shape.bounds;
        break;
    case ShapeKind::Sphere:
    case ShapeKind::Circle:
        data.mSegments = shape.segments;
        break;
    case ShapeKind::Text:
        data.mText = shape.text;
        data.mUseRotation = shape.useRotation;
        data.mHasBackgroundColor = shape.background.has_value();
        data.mBackgroundColor = shape.background.value_or(0);
        data.mDepthTest = shape.depthTest;
        data.mShowBackface = shape.showBackface;
        data.mShowTextBackface = shape.showTextBackface;
        break;
    }
    return data;
}

DebugShapeData removal(uint64_t id) {
    DebugShapeData data;
    data.mId = id;
    return data;
}

void send(ModuleContext &context, std::vector<DebugShapeData> &updates) {
    for (size_t start = 0; start < updates.size(); start += kBatchSize) {
        PrimitiveShapesPacket packet;
        const size_t end = std::min(updates.size(), start + kBatchSize);
        packet.mShapes.assign(updates.begin() + static_cast<std::ptrdiff_t>(start),
                              updates.begin() + static_cast<std::ptrdiff_t>(end));
        context.sendToPlayer(packet);
    }
}

}

void ShapeRenderer::apply(ModuleContext &context, const std::map<std::string, Shape> &desired) {
    const auto now = std::chrono::steady_clock::now();
    std::vector<DebugShapeData> updates;
    for (const auto &[key, shape] : desired) {
        auto found = entries_.find(key);
        if (found == entries_.end()) {
            if (nextId_ == 0) {
                nextId_ = kFirstShapeId;
            }
            found = entries_.emplace(key, Entry{++nextId_, shape, now, 0}).first;
            updates.push_back(encode(found->second.id, shape));
            continue;
        }
        auto &entry = found->second;
        if (entry.shape != shape) {
            entry.shape = shape;
            entry.sent = now;
            entry.resends = 0;
            updates.push_back(encode(entry.id, shape));
        } else if (shape.attachedTo && entry.resends < kAttachedResends && now - entry.sent >= kAttachedResendDelay) {
            entry.sent = now;
            ++entry.resends;
            updates.push_back(encode(entry.id, shape));
        }
    }
    for (auto entry = entries_.begin(); entry != entries_.end();) {
        if (desired.count(entry->first) != 0) {
            ++entry;
            continue;
        }
        updates.push_back(removal(entry->second.id));
        entry = entries_.erase(entry);
    }
    send(context, updates);
}

void ShapeRenderer::clear(ModuleContext &context) {
    apply(context, {});
}

void ShapeRenderer::forget() {
    entries_.clear();
}

}
