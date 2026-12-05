#include "solar/interface/module/ModuleRegistry.h"

#include "ExplosiveCombat.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <limits>
#include <utility>

namespace solar {
namespace {

using namespace explosive;

const std::string kOwner = "anchor_aura";
const std::string kAnchor = "minecraft:respawn_anchor";
const std::string kGlowstone = "minecraft:glowstone";
constexpr double kBlastRadius = 10.0;

class AnchorAura final : public Module {
public:
    AnchorAura()
        : Module({kOwner,
                  "AnchorAura",
                  ModuleCategory::Combat,
                  "Places, charges and detonates confirmed respawn anchors near targets.",
                  false,
                  {"aa"}}),
          range_(decimal("range", "Range", 4.0, 1.0, 6.0, 0.05)), autoPlace_(toggle("auto_place", "Auto-place", false)),
          checkLos_(toggle("check_los", "Check Line of Sight", true)),
          takeFrom_(choice("take_from", "Take Items From", {"Hotbar", "Inventory"}, "Hotbar")),
          includeMobs_(toggle("include_mobs", "Include Mobs", false)),
          stopWhenEating_(toggle("stop_when_eating", "Stop When Eating", true)),
          safeMode_(toggle("safe_mode", "Safe Mode", false)), double_(toggle("double", "Double", false)) {
        setForm("Waits for server-confirmed placement and charge before detonating. Double prepares up to two "
                "anchors before firing. Inventory mode needs a free hotbar slot.",
                false);
        safeMode_.setHint("Require favourable estimated damage and reject potentially lethal self damage. "
                          "Estimates do not include armour or server damage modifiers.");
        onLateClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (rotation_.apply(event.context(), kOwner, packet)) {
                event.markModified();
            }
        });
        onServerPacket<StartGamePacket>([this](StartGamePacket &, PacketEvent &event) {
            reset(event.context());
        });
        onServerPacket<ChangeDimensionPacket>([this](ChangeDimensionPacket &, PacketEvent &event) {
            reset(event.context());
        });
    }

    void onEnable(ModuleContext &context) override {
        reset(context);
    }

    void onDisable(ModuleContext &context) override {
        reset(context);
    }

    void onSettingsChanged(ModuleContext &context) override {
        reset(context);
    }

    void onTick(ModuleContext &context) override {
        const auto &player = context.world().player();
        if (!activePlayer(context) || player.dimensionId == 1 || context.automation().blinking ||
            (stopWhenEating_.value() && context.automation().eating)) {
            reset(context);
            return;
        }
        observe(context);
        if (context.inventory().pending() || Clock::now() - context.automation().lastPlace < kActionDelay) {
            return;
        }
        const auto victims = targets(context, range_.value() + kBlastRadius, includeMobs_.value());
        if (victims.empty()) {
            rotation_.reset(context, kOwner);
            return;
        }
        for (auto &job : jobs_) {
            if (job.phase == Phase::NeedCharge) {
                charge(context, job, victims);
                return;
            }
            if (job.phase != Phase::Ready) {
                return;
            }
        }
        const size_t wanted = double_.value() ? 2 : 1;
        if (!firing_ && jobs_.size() < wanted && acquire(context, victims)) {
            return;
        }
        if (jobs_.empty()) {
            rotation_.reset(context, kOwner);
            return;
        }
        firing_ = true;
        detonate(context, jobs_.front(), victims);
    }

private:
    enum class Phase { WaitPlacement, NeedCharge, WaitCharge, Ready, WaitExplosion };

    struct Job {
        BlockPos position;
        Phase phase = Phase::NeedCharge;
        Clock::time_point since = Clock::now();
        int minimumCharge = 1;
    };

    struct Shield {
        BlockPos anchor;
        BlockPos position;
        Clock::time_point since;
    };

    struct Failure {
        BlockPos position;
        Clock::time_point until;
    };

    static std::optional<int> charges(ModuleContext &context, const BlockPos &position) {
        const auto block = context.blocks().blockAt(position.x, position.y, position.z);
        if (!block.found() || block.state->name != kAnchor) {
            return std::nullopt;
        }
        const auto *charge = block.state->states.get("respawn_anchor_charge");
        if (charge == nullptr || charge->getType() != Tag::Type::Int || charge->asInt() < 0 || charge->asInt() > 4) {
            return std::nullopt;
        }
        return charge->asInt();
    }

    void reset(ModuleContext &context) {
        rotation_.reset(context, kOwner);
        jobs_.clear();
        failures_.clear();
        shield_.reset();
        shielded_.reset();
        firing_ = false;
    }

    void observe(ModuleContext &context) {
        const auto now = Clock::now();
        failures_.erase(std::remove_if(failures_.begin(), failures_.end(),
                                       [now](const Failure &failure) {
                                           return failure.until <= now;
                                       }),
                        failures_.end());
        for (auto job = jobs_.begin(); job != jobs_.end();) {
            const auto block = context.blocks().blockAt(job->position.x, job->position.y, job->position.z);
            const auto charge = charges(context, job->position);
            if (charge && job->phase == Phase::WaitPlacement) {
                job->phase = *charge > 0 ? Phase::Ready : Phase::NeedCharge;
                job->since = now;
            } else if (charge && ((job->phase == Phase::WaitCharge && *charge >= job->minimumCharge) ||
                                  (job->phase == Phase::NeedCharge && *charge > 0))) {
                job->phase = Phase::Ready;
                job->since = now;
            } else if (charge && *charge == 0 && job->phase == Phase::Ready) {
                job->phase = Phase::NeedCharge;
                job->since = now;
            }
            const bool gone = block.found() && block.state->name != kAnchor;
            const auto timeout = job->phase == Phase::Ready ? confirmationTimeout(context) + std::chrono::seconds{5}
                                                            : confirmationTimeout(context);
            const bool failed = now - job->since >= timeout;
            if (failed || (gone && job->phase != Phase::WaitPlacement)) {
                failures_.push_back({job->position, now + std::chrono::seconds{2}});
                rotation_.reset(context, kOwner);
                job = jobs_.erase(job);
                shield_.reset();
                shielded_.reset();
            } else {
                ++job;
            }
        }
        if (jobs_.empty()) {
            firing_ = false;
        }
    }

    bool reserved(const BlockPos &position) const {
        return std::any_of(jobs_.begin(), jobs_.end(),
                           [&](const Job &job) {
                               return job.position == position;
                           }) ||
               std::any_of(failures_.begin(), failures_.end(), [&](const Failure &failure) {
                   return failure.position == position;
               });
    }

    bool useful(ModuleContext &context, const BlockPos &position, const std::vector<const Entity *> &victims) const {
        return worthwhile(context, score(context, centre(position), kBlastRadius, victims, position),
                          safeMode_.value());
    }

    bool acquire(ModuleContext &context, const std::vector<const Entity *> &victims) {
        const int radius = static_cast<int>(std::ceil(range_.value())) + 1;
        auto candidates = context.blocks().find(context.world().player().position, radius, [](const BlockState &block) {
            return block.name == kAnchor;
        });
        const auto nearestVictim = [&](const BlockPos &position) {
            double nearest = std::numeric_limits<double>::max();
            for (const auto *victim : victims) {
                nearest = std::min(nearest, distanceSquared(centre(position), toCombatVec(victim->feetPosition())));
            }
            return nearest;
        };
        std::sort(candidates.begin(), candidates.end(), [&](const BlockPos &a, const BlockPos &b) {
            const auto da = nearestVictim(a);
            const auto db = nearestVictim(b);
            if (da != db) {
                return da < db;
            }
            return std::array{a.x, a.y, a.z} < std::array{b.x, b.y, b.z};
        });
        size_t evaluated = 0;
        for (const auto &position : candidates) {
            if (reserved(position) || !interaction(context, position, range_.value(), checkLos_.value())) {
                continue;
            }
            if (++evaluated > 16) {
                break;
            }
            const auto charge = charges(context, position);
            if (charge && useful(context, position, victims)) {
                jobs_.push_back({position, *charge > 0 ? Phase::Ready : Phase::NeedCharge, Clock::now()});
                return true;
            }
        }
        if (!autoPlace_.value()) {
            return false;
        }
        const auto anchorSlot = item(context, kAnchor, takeFrom_.value() == "Inventory");
        if (!anchorSlot || !item(context, kGlowstone, takeFrom_.value() == "Inventory")) {
            return false;
        }
        std::optional<BlockPos> best;
        std::optional<BlockSupport> bestSupport;
        double bestScore = -std::numeric_limits<double>::infinity();
        evaluated = 0;
        for (const auto *victim : victims) {
            const auto feet = victim->feetPosition();
            const int x = static_cast<int>(std::floor(feet.x));
            const int y = static_cast<int>(std::floor(feet.y));
            const int z = static_cast<int>(std::floor(feet.z));
            for (int dy : {0, -1}) {
                for (int dx = -1; dx <= 1; ++dx) {
                    for (int dz = -1; dz <= 1; ++dz) {
                        const BlockPos position{x + dx, y + dy, z + dz};
                        if (reserved(position) || !reachable(context, centre(position), range_.value() + 0.9)) {
                            continue;
                        }
                        const auto against = support(context, position, range_.value(), checkLos_.value());
                        if (!against || evaluated >= 24) {
                            continue;
                        }
                        ++evaluated;
                        const auto estimate = score(context, centre(position), kBlastRadius, victims, position);
                        if (worthwhile(context, estimate, safeMode_.value()) &&
                            estimate.value(safeMode_.value()) > bestScore) {
                            best = position;
                            bestSupport = against;
                            bestScore = estimate.value(safeMode_.value());
                        }
                    }
                }
            }
        }
        if (!best) {
            return false;
        }
        if (!rotation_.prepare(context, kOwner, toCombatVec(bestSupport->point()), ServerAim::kServerSide)) {
            return true;
        }
        if (!click(context, *anchorSlot, *bestSupport, kAnchor)) {
            return false;
        }
        jobs_.push_back({*best, Phase::WaitPlacement, Clock::now()});
        rotation_.reset(context, kOwner);
        return true;
    }

    void charge(ModuleContext &context, Job &job, const std::vector<const Entity *> &victims, bool fill = false) {
        if (!useful(context, job.position, victims)) {
            rotation_.reset(context, kOwner);
            return;
        }
        const auto charge = charges(context, job.position);
        if (!charge || *charge >= 4 || (*charge > 0 && !fill)) {
            return;
        }
        const auto slot = item(context, kGlowstone, takeFrom_.value() == "Inventory");
        const auto hit = interaction(context, job.position, range_.value(), checkLos_.value());
        if (!slot || !hit || !rotation_.prepare(context, kOwner, toCombatVec(hit->point()), ServerAim::kServerSide)) {
            return;
        }
        if (click(context, *slot, *hit, kGlowstone)) {
            job.phase = Phase::WaitCharge;
            job.since = Clock::now();
            job.minimumCharge = *charge + 1;
            rotation_.reset(context, kOwner);
        }
    }

    bool shieldReady(ModuleContext &context, const BlockPos &anchor) {
        if (!moduleEnabled(context, "safe_anchor") || (shielded_ && *shielded_ == anchor)) {
            return true;
        }
        if (shield_ && shield_->anchor == anchor) {
            const auto block = context.blocks().blockAt(shield_->position.x, shield_->position.y, shield_->position.z);
            if (block.found() && block.state->name == kGlowstone) {
                shielded_ = anchor;
                shield_.reset();
                return true;
            }
            if (Clock::now() - shield_->since >= confirmationTimeout(context)) {
                failures_.push_back({anchor, Clock::now() + std::chrono::seconds{2}});
                jobs_.clear();
                shield_.reset();
                firing_ = false;
                rotation_.reset(context, kOwner);
            }
            return false;
        }
        const auto delta = toCombatVec(context.world().player().feetPosition()) - centre(anchor);
        BlockPos position = anchor;
        if (std::abs(delta.x) >= std::abs(delta.z)) {
            position.x += delta.x >= 0.0 ? 1 : -1;
        } else {
            position.z += delta.z >= 0.0 ? 1 : -1;
        }
        const NavigationWorld terrain(context.blocks());
        if (terrain.known(position) && !terrain.boxes(position).empty()) {
            shielded_ = anchor;
            return true;
        }
        const auto hit = support(context, position, range_.value(), checkLos_.value());
        const auto slot = item(context, kGlowstone, takeFrom_.value() == "Inventory");
        if (hit && slot && rotation_.prepare(context, kOwner, toCombatVec(hit->point()), ServerAim::kServerSide) &&
            click(context, *slot, *hit, kGlowstone)) {
            shield_ = Shield{anchor, position, Clock::now()};
            rotation_.reset(context, kOwner);
        }
        return false;
    }

    void detonate(ModuleContext &context, Job &job, const std::vector<const Entity *> &victims) {
        const auto chargeCount = charges(context, job.position);
        if (!chargeCount || *chargeCount <= 0 || !shieldReady(context, job.position)) {
            return;
        }
        if (!useful(context, job.position, victims)) {
            rotation_.reset(context, kOwner);
            return;
        }
        auto &inventory = context.inventory();
        const bool offhandGlowstone = itemIdentifier(inventory.item({ContainerKind::Offhand, 0})) == kGlowstone;
        const auto usable = [&](int slot) {
            const auto &stack = inventory.item({ContainerKind::Inventory, slot});
            if (*chargeCount >= 4) {
                return true;
            }
            return stack.isAir() ? !offhandGlowstone : itemIdentifier(stack) != kGlowstone;
        };
        int slot = inventory.selectedSlot();
        if (slot < 0 || slot >= Inventory::kHotbarSize || !usable(slot)) {
            slot = -1;
            for (int candidate = 0; candidate < Inventory::kHotbarSize; ++candidate) {
                if (usable(candidate)) {
                    slot = candidate;
                    break;
                }
            }
        }
        const auto hit = interaction(context, job.position, range_.value(), checkLos_.value());
        if (slot < 0) {
            charge(context, job, victims, true);
            return;
        }
        if (!hit || !rotation_.prepare(context, kOwner, toCombatVec(hit->point()), ServerAim::kServerSide)) {
            return;
        }
        if (click(context, slot, *hit)) {
            job.phase = Phase::WaitExplosion;
            job.since = Clock::now();
            rotation_.reset(context, kOwner);
            shielded_.reset();
        }
    }

    DecimalSetting &range_;
    ToggleSetting &autoPlace_;
    ToggleSetting &checkLos_;
    ChoiceSetting &takeFrom_;
    ToggleSetting &includeMobs_;
    ToggleSetting &stopWhenEating_;
    ToggleSetting &safeMode_;
    ToggleSetting &double_;
    Rotation rotation_;
    std::vector<Job> jobs_;
    std::vector<Failure> failures_;
    std::optional<Shield> shield_;
    std::optional<BlockPos> shielded_;
    bool firing_ = false;
};

SOLAR_MODULE(AnchorAura);

}
}
