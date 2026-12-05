#include "solar/core/ChatStyle.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Network/Client/ClientConnectionRequest.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/BossEventPacket.h"
#include "Protocol/Packets/CommandOutputPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetDisplayObjectivePacket.h"
#include "Protocol/Packets/SetScorePacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/TextPacket.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace solar {
namespace {

constexpr size_t kMaximumCharacters = 30;

std::string trim(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

size_t sequenceLength(unsigned char lead) {
    if (lead < 0x80) {
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        return 2;
    }
    if ((lead & 0xF0) == 0xE0) {
        return 3;
    }
    if ((lead & 0xF8) == 0xF0) {
        return 4;
    }
    return 0;
}

std::string sanitize(const std::string &raw) {
    const auto text = trim(raw);
    std::string result;
    size_t count = 0;
    size_t index = 0;
    while (index < text.size() && count < kMaximumCharacters) {
        const auto lead = static_cast<unsigned char>(text[index]);
        const size_t length = sequenceLength(lead);
        if (length == 0 || index + length > text.size()) {
            ++index;
            continue;
        }
        if (length == 1 && (lead < 0x20 || lead == 0x7f)) {
            ++index;
            continue;
        }
        result.append(text, index, length);
        index += length;
        ++count;
    }
    return trim(result);
}

std::string replaceAll(std::string text, const std::string &from, const std::string &to) {
    size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
    return text;
}

class Nickname final : public Module {
public:
    Nickname()
        : Module({"nickname", "Nickname", ModuleCategory::Misc, "Shows you a different name, only on your screen.",
                  false, {"nick"}}),
          value_(text("value", "Nickname", "", 128)) {
        setUsages({"<name...>"});
        setForm(chat::gray() + "Only you see this name. The server and other players still see your real name.\n" +
                    chat::gray() + "Leave it empty to clear it.\n" + chat::gray() + "Shortcuts: " + chat::code('6') +
                    ".nick <name>" + chat::gray() + ", " + chat::code('6') + ".nickclear",
                false);
        onServerPacket<TextPacket>([this](TextPacket &packet, PacketEvent &event) {
            rewrite(event, [&packet](const auto &apply) {
                apply(packet.mSourceName);
                apply(packet.mMessage);
                apply(packet.mFilteredMessage);
                for (auto &parameter : packet.mParameters) {
                    apply(parameter);
                }
            });
        });
        onServerPacket<PlayerListPacket>([this](PlayerListPacket &packet, PacketEvent &event) {
            const auto names = rewriteNames(event.context());
            if (!names) {
                return;
            }
            for (auto &entry : packet.mEntries) {
                if (entry.mName == names->first) {
                    entry.mName = names->second;
                    event.markModified();
                }
            }
        });
        onServerPacket<AddPlayerPacket>([this](AddPlayerPacket &packet, PacketEvent &event) {
            const auto names = rewriteNames(event.context());
            if (!names) {
                return;
            }
            if (packet.mUsername == names->first) {
                packet.mUsername = names->second;
            }
            rewriteMetadata(packet.mMetadata, *names);
            event.markModified();
        });
        onServerPacket<SetActorDataPacket>([this](SetActorDataPacket &packet, PacketEvent &event) {
            const auto names = rewriteNames(event.context());
            if (!names) {
                return;
            }
            rewriteMetadata(packet.mMetadata, *names);
            event.markModified();
        });
        onServerPacket<SetScorePacket>([this](SetScorePacket &packet, PacketEvent &event) {
            if (packet.mAction != SetScorePacket::Action::Change) {
                return;
            }
            rewrite(event, [&packet](const auto &apply) {
                for (auto &info : packet.mInfos) {
                    apply(info.mName);
                }
            });
        });
        onServerPacket<BossEventPacket>([this](BossEventPacket &packet, PacketEvent &event) {
            rewrite(event, [&packet](const auto &apply) {
                apply(packet.mTitle);
                apply(packet.mFilteredTitle);
            });
        });
        onServerPacket<SetTitlePacket>([this](SetTitlePacket &packet, PacketEvent &event) {
            rewrite(event, [&packet](const auto &apply) {
                apply(packet.mText);
                apply(packet.mFilteredTitleText);
            });
        });
        onServerPacket<SetDisplayObjectivePacket>([this](SetDisplayObjectivePacket &packet, PacketEvent &event) {
            rewrite(event, [&packet](const auto &apply) {
                apply(packet.mDisplayName);
            });
        });
        onServerPacket<CommandOutputPacket>([this](CommandOutputPacket &packet, PacketEvent &event) {
            rewrite(event, [&packet](const auto &apply) {
                for (auto &message : packet.mMessages) {
                    apply(message.mMessageId);
                    for (auto &parameter : message.mParameters) {
                        apply(parameter);
                    }
                }
            });
        });
    }

    void onEnable(ModuleContext &context) override {
        refresh(context, true);
    }

    void onDisable(ModuleContext &context) override {
        refresh(context, false);
    }

    void onSettingsChanged(ModuleContext &context) override {
        refresh(context, true);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        std::string raw;
        for (const auto &argument : arguments) {
            raw += (raw.empty() ? "" : " ") + argument;
        }
        const auto nick = sanitize(raw);
        if (nick.empty()) {
            context.message(chat::red() + tr(context, "Provide a nickname, e.g. .nick Steve. Use .nickclear to reset."));
            return true;
        }
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return false;
        }
        host->setSetting(*this, value_, nick);
        if (!host->isEnabled(*this)) {
            host->setEnabled(*this, true);
        }
        context.message(chat::code('6') + trf(context, "Your nickname has been set to {0}. Only you see it - the server and other players still see your real name.",
                                            {chat::code('f') + nick + chat::code('6')}));
        return true;
    }

private:
    using Names = std::pair<std::string, std::string>;

    std::optional<Names> rewriteNames(ModuleContext &context) const {
        const auto &real = context.identity().mDisplayName;
        const auto nick = sanitize(value_.value());
        if (real.empty() || nick.empty() || real == nick) {
            return std::nullopt;
        }
        return Names{real, nick};
    }

    template <typename Visit> void rewrite(PacketEvent &event, Visit visit) {
        const auto names = rewriteNames(event.context());
        if (!names) {
            return;
        }
        bool changed = false;
        visit([&names, &changed](std::string &text) {
            auto replaced = replaceAll(text, names->first, names->second);
            if (replaced != text) {
                text = std::move(replaced);
                changed = true;
            }
        });
        if (changed) {
            event.markModified();
        }
    }

    static void rewriteMetadata(EntityDataMap &metadata, const Names &names) {
        for (auto &entry : metadata.mEntries) {
            if ((entry.mId == kEntityNameKey || entry.mId == kEntityNameRawTextKey) &&
                entry.mFormat == EntityDataFormat::String) {
                entry.mStringValue = replaceAll(entry.mStringValue, names.first, names.second);
            }
        }
    }

    void refresh(ModuleContext &context, bool enabled) {
        const auto &world = context.world();
        std::string display = context.identity().mDisplayName;
        if (const auto nick = sanitize(value_.value()); enabled && !nick.empty()) {
            display = nick;
        }
        if (const auto &entry = world.selfListEntry()) {
            PlayerListPacket::Entry removal(entry->mUuid);
            removal.mAction = PlayerListPacket::Action::Remove;
            PlayerListPacket remove;
            remove.mEntries.push_back(removal);
            context.sendToPlayer(remove);
            auto renamed = *entry;
            renamed.mName = display;
            PlayerListPacket add;
            add.mEntries.push_back(renamed);
            context.sendToPlayer(add);
        }
        EntityDataEntry name;
        name.mId = kEntityNameKey;
        name.mFormat = EntityDataFormat::String;
        name.mStringValue = display;
        SetActorDataPacket data;
        data.mRuntimeActorId = static_cast<int64_t>(world.player().runtimeId);
        data.mMetadata.mEntries.push_back(name);
        data.mTick = world.player().tick;
        context.sendToPlayer(data);
    }

    TextSetting &value_;
};

SOLAR_MODULE(Nickname);

}
}
