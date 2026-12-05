#include "solar/game/world/Skin.h"

#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleContext.h"
#include "solar/network/login/LoginSkin.h"

#include "Protocol/Packets/PlayerSkinPacket.h"

#include <algorithm>
#include <cctype>

namespace solar {
namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

}

bool setSkin(ModuleContext &context, const SerializedSkin &skin) {
    const auto &self = context.world().selfListEntry();
    if (!self) {
        return false;
    }
    PlayerSkinPacket packet;
    packet.mUuid = self->mUuid;
    packet.mSkin = classicSkinForUpdate(skin);
    packet.mNewSkinName = packet.mSkin.mSkinId;
    packet.mClientAuthored = true;
    context.sendToServer(packet);
    context.sendToPlayer(packet);
    return true;
}

bool restoreSkin(ModuleContext &context) {
    const auto &self = context.world().selfListEntry();
    return self && setSkin(context, self->mSkin);
}

const PlayerListPacket::Entry *findListPlayer(ModuleContext &context, const std::string &name) {
    if (name.empty()) {
        return nullptr;
    }
    const auto wanted = lower(name);
    const auto &self = context.world().selfListEntry();
    const PlayerListPacket::Entry *prefix = nullptr;
    for (const auto &entry : context.world().listEntries()) {
        const auto candidate = lower(entry.mName);
        if (candidate == wanted) {
            return &entry;
        }
        if (prefix == nullptr && candidate.rfind(wanted, 0) == 0 && !(self && entry.mUuid == self->mUuid)) {
            prefix = &entry;
        }
    }
    return prefix;
}

}
