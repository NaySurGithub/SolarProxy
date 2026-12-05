#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Inventory.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/module/Translate.h"

#include <cctype>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int kShulkerSlots = 27;

struct PreviewEntry {
    int slot = 0;
    std::string name;
    int count = 0;
    int metadata = 0;
};

bool isShulkerBox(const std::string &name) {
    const std::string suffix = "shulker_box";
    return name.compare(0, 10, "minecraft:") == 0 && name.size() >= suffix.size() &&
           name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::optional<int> integer(const Tag &tag, const std::string &key) {
    const auto *value = tag.get(key);
    if (value == nullptr) {
        return std::nullopt;
    }
    switch (value->getType()) {
    case Tag::Type::Byte:
        return static_cast<int>(static_cast<uint8_t>(value->asByte()));
    case Tag::Type::Short:
        return value->asShort();
    case Tag::Type::Int:
        return value->asInt();
    case Tag::Type::Long:
        return static_cast<int>(value->asLong());
    default:
        return std::nullopt;
    }
}

std::optional<std::string> displayName(const Tag &tag) {
    const auto *display = tag.get("display");
    if (display == nullptr || !display->isCompound()) {
        return std::nullopt;
    }
    const auto name = display->getString("Name");
    if (name.empty()) {
        return std::nullopt;
    }
    return name;
}

const Tag *itemsList(const Tag &tag) {
    if (const auto *items = tag.get("Items"); items != nullptr && items->isList()) {
        return items;
    }
    if (const auto *nested = tag.get("tag"); nested != nullptr && nested->isCompound()) {
        if (const auto *items = nested->get("Items"); items != nullptr && items->isList()) {
            return items;
        }
    }
    return nullptr;
}

std::string prettyName(const std::string &identifier) {
    std::string name = identifier;
    if (const auto colon = name.find(':'); colon != std::string::npos) {
        name = name.substr(colon + 1);
    }
    if (name.empty()) {
        return identifier;
    }
    std::string result;
    bool startOfWord = true;
    for (const char character : name) {
        if (character == '_' || character == ' ') {
            if (!result.empty() && result.back() != ' ') {
                result += ' ';
            }
            startOfWord = true;
            continue;
        }
        result += startOfWord ? static_cast<char>(std::toupper(static_cast<unsigned char>(character))) : character;
        startOfWord = false;
    }
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result;
}

std::vector<PreviewEntry> entries(const Tag &tag) {
    std::vector<PreviewEntry> result;
    if (!tag.isCompound()) {
        return result;
    }
    const auto *items = itemsList(tag);
    if (items == nullptr) {
        return result;
    }
    for (const auto &item : items->getList()) {
        if (!item.isCompound()) {
            continue;
        }
        const auto identifier = item.getString("Name");
        if (identifier.empty() || identifier == "minecraft:air") {
            continue;
        }
        PreviewEntry entry;
        entry.slot = integer(item, "Slot").value_or(0);
        const auto count = integer(item, "Count");
        entry.count = count && *count > 0 ? *count : 1;
        entry.metadata = integer(item, "Damage").value_or(0);
        entry.name = prettyName(identifier);
        if (const auto *inner = item.get("tag"); inner != nullptr && inner->isCompound()) {
            if (const auto custom = displayName(*inner)) {
                entry.name = *custom;
            }
        }
        result.push_back(std::move(entry));
    }
    return result;
}

class ShulkerPeekCommand final : public Command {
public:
    ShulkerPeekCommand()
        : Command({"shulkerpeek", {"peek"}, "preview the contents of your held shulker box", ""}) {
    }

    void execute(CommandContext &context) override {
        auto &session = context.session();
        const auto &held = session.inventory().heldItem();
        const auto identifier = itemIdentifier(held);
        if (held.isAir() || held.mCount == 0 || !isShulkerBox(identifier)) {
            context.error(tr(session, "You must be holding a shulker box to preview it."));
            return;
        }
        std::string name;
        if (held.mTag.isCompound()) {
            name = displayName(held.mTag).value_or("");
        }
        if (name.empty()) {
            name = prettyName(identifier);
        }
        const auto items = entries(held.mTag);
        std::string text = chat::code('6') + trf(session, "Item: {0}", {name}) + "\n" + chat::code('6') +
                           trf(session, "Used Slots: {0}/{1}",
                               {std::to_string(items.size()), std::to_string(kShulkerSlots)});
        if (items.empty()) {
            text += "\n" + chat::gray() + tr(session, "This shulker is empty.");
        }
        for (const auto &entry : items) {
            auto label = entry.name;
            if (entry.metadata != 0) {
                label += " " + chat::gray() + "(" + std::to_string(entry.metadata) + ")";
            }
            char slot[8];
            std::snprintf(slot, sizeof(slot), "%02d", entry.slot);
            text += "\n" + chat::gray() + "[" + slot + "] " + chat::code('6') + std::to_string(entry.count) + "x " +
                    chat::code('f') + label;
        }
        CustomForm form("Solar");
        form.label(text);
        session.showForm(form, [](const json::Value *) {});
    }
};

SOLAR_COMMAND(ShulkerPeekCommand);

}
}
