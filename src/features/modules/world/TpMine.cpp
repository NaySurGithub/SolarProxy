#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/Teleporter.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace solar {
namespace {

const std::vector<std::string> kOres = {"All",      "Coal",  "Iron",    "Copper", "Gold",          "Redstone",
                                        "Lapis",    "Diamond", "Emerald", "Quartz", "Ancient Debris"};
const std::string kNamespace = "minecraft:";

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

std::string withoutNamespace(const std::string &name) {
    return name.compare(0, kNamespace.size(), kNamespace) == 0 ? name.substr(kNamespace.size()) : name;
}

bool isOre(const std::string &name) {
    const auto shortName = withoutNamespace(name);
    return shortName.find("_ore") != std::string::npos || shortName == "ancient_debris";
}

bool oreMatches(const std::string &blockName, std::string selection) {
    selection = lowered(selection);
    const auto first = selection.find_first_not_of(" \t");
    selection = first == std::string::npos ? std::string() : selection.substr(first, selection.find_last_not_of(" \t") - first + 1);
    std::replace(selection.begin(), selection.end(), ' ', '_');
    selection = withoutNamespace(selection);
    const auto name = withoutNamespace(lowered(blockName));
    if (selection.empty() || selection == "all") {
        return true;
    }
    if (selection == "ancient_debris") {
        return name == "ancient_debris";
    }
    if (selection == "quartz") {
        return name == "nether_quartz_ore";
    }
    const std::string suffix = "_ore";
    return name.find(selection) != std::string::npos && name.size() >= suffix.size() &&
           name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool sneaking(const PlayerAuthInputPacket &input) {
    for (const auto flag : {PlayerAuthInputData::Sneaking, PlayerAuthInputData::SneakDown,
                            PlayerAuthInputData::PersistSneak, PlayerAuthInputData::StartSneaking,
                            PlayerAuthInputData::SneakPressedRaw, PlayerAuthInputData::SneakCurrentRaw}) {
        if (input.hasInputFlag(static_cast<int32_t>(flag))) {
            return true;
        }
    }
    return false;
}

std::string displayName(const std::string &blockName) {
    auto name = withoutNamespace(blockName);
    std::replace(name.begin(), name.end(), '_', ' ');
    return name;
}

class TpMine final : public Module {
public:
    TpMine()
        : Module({"tp_mine", "TPMine", ModuleCategory::World, "configure or use ore teleport"}),
          ore_(choice("ore", "Ore", kOres, "All")),
          mode_(choice("mode", "Teleport Mode", teleportModeNames(), teleportModeNames().front())) {
        setUsages({"<ore> [normal|tween|safe_tween]"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            auto &context = event.context();
            if (moduleEnabled(context, "free_cam")) {
                reset();
                return;
            }
            const bool now = sneaking(packet);
            const bool was = sneaking_;
            sneaking_ = now;
            if (!now || was) {
                return;
            }
            const auto result = teleport(context, ore_.value(), mode_.value(), true);
            if (!result) {
                context.message(chat::red() + tr(context, "No next matching ore was found in the loaded chunks."));
                return;
            }
            const auto &[position, name] = *result;
            context.message(chat::green() + trf(context, "{0} selected {1} at {2}.",
                                               {"TPMine", chat::code('6') + displayName(name) + chat::green(),
                                                chat::code('6') + std::to_string(position.x) + ", " + std::to_string(position.y) +
                                                    ", " + std::to_string(position.z) + chat::green()}));
        });
    }

    void onEnable(ModuleContext &) override {
        reset();
    }

    void onDisable(ModuleContext &) override {
        reset();
    }

    void onSettingsChanged(ModuleContext &) override {
        reset();
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        auto selected = lowered(arguments.front());
        const auto known = std::find_if(kOres.begin(), kOres.end(), [&selected](const std::string &ore) {
            auto option = lowered(ore);
            std::replace(option.begin(), option.end(), ' ', '_');
            return option == selected;
        });
        if (known == kOres.end()) {
            return false;
        }
        std::string mode = teleportModeNames().front();
        if (arguments.size() >= 2) {
            if (!parseTeleportMode(arguments[1])) {
                return false;
            }
            mode = arguments[1];
        }
        const auto result = teleport(context, selected, mode, false);
        if (!result) {
            context.message(chat::red() + tr(context, "No matching ore was found in the loaded chunks."));
            return true;
        }
        const auto &[position, name] = *result;
        const auto parsed = parseTeleportMode(mode);
        const bool tween = parsed && isTweenMode(*parsed);
        context.message(chat::green() + trf(context, tween ? "Tweening to {0} at {1}." : "Teleported to {0} at {1}.",
                                           {chat::code('6') + displayName(name) + chat::green(),
                                            chat::code('6') + std::to_string(position.x) + ", " + std::to_string(position.y) + ", " +
                                                std::to_string(position.z) + chat::green()}));
        return true;
    }

private:
    void reset() {
        sneaking_ = false;
        lastTarget_.reset();
    }

    static bool fallingBlockAbove(ModuleContext &context, const BlockPos &position) {
        for (int offset = 1; offset <= 2; ++offset) {
            const auto name = blockNameAt(context.blocks(), position.x, position.y + offset, position.z);
            if (!name) {
                continue;
            }
            const auto shortName = withoutNamespace(lowered(*name));
            if (shortName == "sand" || shortName == "red_sand" || shortName == "suspicious_sand" ||
                shortName == "gravel" || shortName == "suspicious_gravel") {
                return true;
            }
        }
        return false;
    }

    std::optional<std::pair<BlockPos, std::string>> teleport(ModuleContext &context, const std::string &ore,
                                                             const std::string &mode, bool next) {
        const auto &player = context.world().player();
        const auto excluded = next && lastTarget_ && lastTarget_->first == player.dimensionId
                                  ? std::optional<BlockPos>(lastTarget_->second)
                                  : std::nullopt;
        const auto &blocks = context.blocks();
        const auto found = blocks.findLoaded([&ore](const BlockState &state) {
            return isOre(state.name) && oreMatches(state.name, ore);
        });
        double bestDistance = std::numeric_limits<double>::max();
        std::optional<std::pair<BlockPos, std::string>> best;
        for (const auto &position : found) {
            if ((excluded && *excluded == position) || fallingBlockAbove(context, position)) {
                continue;
            }
            const double x = position.x + 0.5 - player.position.x;
            const double y = position.y + 1.0 - player.position.y;
            const double z = position.z + 0.5 - player.position.z;
            const double distance = x * x + y * y + z * z;
            if (distance < bestDistance) {
                bestDistance = distance;
                best = std::make_pair(position, blockNameAt(blocks, position.x, position.y, position.z).value_or(""));
            }
        }
        if (!best) {
            return std::nullopt;
        }
        const Position destination{best->first.x + 0.5, best->first.y + 1.0, best->first.z + 0.5};
        context.teleporter().teleportWithMode(destination, parseTeleportMode(mode).value_or(TeleportMode::Normal));
        if (next) {
            lastTarget_ = std::make_pair(player.dimensionId, best->first);
        }
        return best;
    }

    ChoiceSetting &ore_;
    ChoiceSetting &mode_;
    bool sneaking_ = false;
    std::optional<std::pair<int, BlockPos>> lastTarget_;
};

SOLAR_MODULE(TpMine);

}
}
