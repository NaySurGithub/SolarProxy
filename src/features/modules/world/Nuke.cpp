#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int kMinimumRadius = 1;
constexpr int kMaximumRadius = 100;
constexpr int kActionsPerInput = 35;
constexpr size_t kMaximumJobs = size_t{1} << 15;

struct Job {
    Vector3i position;
    int32_t face = 0;
};

class Nuke final : public Module {
public:
    Nuke()
        : Module({"nuke", "Nuke", ModuleCategory::World, "toggle nuke or set its radius"}),
          radius_(integer("size", "Radius", 1, kMinimumRadius, kMaximumRadius)) {
        setArrayInfo({"size"});
        setUsages({"<size>"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            for (const auto &action : packet.mPlayerActions) {
                if (action.mAction == PlayerActionType::StartBreak) {
                    arm(event.context(), action.mBlockPosition, action.mFace);
                }
            }
            if (apply(packet)) {
                event.markModified();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        context.message(chat::code('6') + tr(context, "Break a block to destroy everything around it."));
    }

    void onDisable(ModuleContext &) override {
        jobs_.clear();
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        int size = 0;
        try {
            size_t used = 0;
            size = std::stoi(arguments.front(), &used);
            if (used != arguments.front().size()) {
                return false;
            }
        } catch (const std::exception &) {
            return false;
        }
        if (size < kMinimumRadius || size > kMaximumRadius) {
            context.message(chat::red() + trf(context, "Amount is out of range ({0}-{1})",
                                             {std::to_string(kMinimumRadius), std::to_string(kMaximumRadius)}));
            return true;
        }
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return false;
        }
        host->setSetting(*this, radius_, std::to_string(size));
        context.message(chat::code('6') + trf(context, "{0} radius has been set to {1}!", {"Nuke", chat::code('6') + std::to_string(size)}));
        if (!host->isEnabled(*this)) {
            host->setEnabled(*this, true);
        }
        return true;
    }

private:
    void arm(ModuleContext &context, const Vector3i &center, int32_t face) {
        const int size = std::clamp(radius_.value(), kMinimumRadius, kMaximumRadius);
        int minX = center.x - size;
        int maxX = center.x + size;
        int minY = center.y - size;
        int maxY = center.y + size;
        int minZ = center.z - size;
        int maxZ = center.z + size;
        switch (face) {
        case 0:
            minY = center.y;
            maxY = center.y + 2 * size;
            break;
        case 1:
            minY = center.y - 2 * size;
            maxY = center.y;
            break;
        case 2:
            minZ = center.z - 2 * size;
            maxZ = center.z;
            break;
        case 3:
            minZ = center.z;
            maxZ = center.z + 2 * size;
            break;
        case 4:
            minX = center.x - 2 * size;
            maxX = center.x;
            break;
        case 5:
            minX = center.x;
            maxX = center.x + 2 * size;
            break;
        default:
            break;
        }
        const auto &blocks = context.blocks();
        const auto range = blocks.heightRange(blocks.dimension());
        minY = std::max(minY, range.minimumY());
        maxY = std::min(maxY, range.maximumY());
        if (maxY < minY) {
            return;
        }
        std::deque<Job> jobs;
        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX; ++x) {
                for (int z = minZ; z <= maxZ; ++z) {
                    const auto lookup = blocks.blockAt(x, y, z);
                    if (lookup.result != BlockLookupResult::Found || lookup.state->name.empty() ||
                        lookup.state->name == "minecraft:air") {
                        continue;
                    }
                    jobs.push_back({{x, y, z}, face});
                    if (jobs.size() >= kMaximumJobs) {
                        jobs_ = std::move(jobs);
                        return;
                    }
                }
            }
        }
        jobs_ = std::move(jobs);
    }

    bool apply(PlayerAuthInputPacket &input) {
        if (jobs_.empty()) {
            return false;
        }
        int budget = kActionsPerInput;
        while (!jobs_.empty() && budget >= 2) {
            const auto job = jobs_.front();
            jobs_.pop_front();
            for (const auto type : {PlayerActionType::StartBreak, PlayerActionType::BlockPredictDestroy}) {
                PlayerBlockActionData action;
                action.mAction = type;
                action.mBlockPosition = job.position;
                action.mFace = job.face;
                input.mPlayerActions.push_back(action);
            }
            budget -= 2;
        }
        addInputFlag(input, PlayerAuthInputData::PerformBlockActions);
        return true;
    }

    IntegerSetting &radius_;
    std::deque<Job> jobs_;
};

SOLAR_MODULE(Nuke);

}
}
