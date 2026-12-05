#include "solar/interface/command/Command.h"
#include "solar/core/ChatStyle.h"
#include "solar/game/world/Teleporter.h"
#include "solar/interface/module/Translate.h"

namespace solar {
namespace {

constexpr double kEyeHeight = 1.62;

void teleportToSurface(ModuleContext &session, TeleportMode mode) {
    const auto surface = session.teleporter().teleportToNearestSurface(mode);
    if (!surface) {
        if (!session.teleporter().lastTargetUnreachable()) {
            session.message(chat::failure(tr(session, "No safe loaded surface was found nearby.")));
        }
        return;
    }
    const auto green = chat::green();
    const auto position = chat::highlight(chat::decimal(surface->x) + ", " + chat::decimal(surface->y - kEyeHeight) +
                                          ", " + chat::decimal(surface->z));
    const std::string pattern =
        isTweenMode(mode) ? SOLAR_TEXT("Tweening to the surface at {0}.") : SOLAR_TEXT("Teleported to the surface at {0}.");
    session.message(green + trf(session, pattern, {position + green}));
}

class SurfaceTPCommand final : public Command {
public:
    SurfaceTPCommand()
        : Command({"surfacetp", {"surface"}, "Teleports you to the nearest safe surface", "[normal|tween|safe_tween]"}) {
    }

    void execute(CommandContext &context) override {
        auto &session = context.session();
        if (context.count() == 0) {
            MenuForm menu("SurfaceTP");
            menu.body(tr(session, "Choose the teleport mode."))
                .button(tr(session, "Normal"))
                .button(tr(session, "Tween"))
                .button(tr(session, "Safe Tween"));
            session.showMenu(menu, [&session](size_t button) {
                teleportToSurface(session, static_cast<TeleportMode>(button));
            });
            return;
        }
        const auto mode = parseTeleportMode(context.argument(0));
        if (!mode) {
            throw CommandUsageError("unknown teleport mode");
        }
        teleportToSurface(session, *mode);
    }
};

SOLAR_COMMAND(SurfaceTPCommand);

}
}
