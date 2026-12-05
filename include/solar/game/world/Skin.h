#pragma once

#include "Protocol/Packets/PlayerListPacket.h"

#include <string>

namespace solar {

class ModuleContext;

bool setSkin(ModuleContext &context, const SerializedSkin &skin);

bool restoreSkin(ModuleContext &context);

const PlayerListPacket::Entry *findListPlayer(ModuleContext &context, const std::string &name);

}
