#include "solar/interface/module/Notifications.h"

#include "solar/game/world/Combat.h"
#include "solar/interface/module/ModuleContext.h"

#include "Protocol/Packets/ToastRequestPacket.h"

#include <chrono>

namespace solar {
namespace {

constexpr size_t kQueueLimit = 8;

}

void notify(ModuleContext &context, const std::string &title, const std::string &text) {
    if (moduleEnabled(context, "ghost")) {
        return;
    }
    if (moduleEnabled(context, "notifications")) {
        auto &queue = context.automation().notifications;
        queue.push_back({title, text, {}});
        while (queue.size() > kQueueLimit) {
            queue.pop_front();
        }
        return;
    }
    ToastRequestPacket toast;
    toast.mTitle = title;
    toast.mContent = text;
    context.sendToPlayer(toast);
}

}
