#include "solar/interface/module/ModuleRegistry.h"

#include "ExplosiveCombat.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/StartGamePacket.h"

#include <limits>
#include <map>
#include <set>
#include <utility>

namespace solar {
namespace {

using namespace explosive;

const std::string kOwner = "auto_crystal";
const std::string kCrystal = "minecraft:end_crystal";
const std::string kObsidian = "minecraft:obsidian";
constexpr double kBlastRadius = 12.0;
constexpr size_t kMaximumTickets = 32;

bool isCrystal(const Entity &entity) {
    return entity.identifier == "minecraft:ender_crystal" || entity.identifier == "minecraft:end_crystal";
}

bool validBase(const BlockLookup &block) {
    return block.found() && (block.state->name == kObsidian || block.state->name == "minecraft:bedrock");
}

CombatVec spawnPoint(const BlockPos &base) {
    return {base.x + 0.5, base.y + 1.0, base.z + 0.5};
}

bool aboveBase(const Entity &entity, const BlockPos &base) {
    const auto position = toCombatVec(entity.position);
    const auto expected = spawnPoint(base);
    return std::abs(position.x - expected.x) < 0.25 && std::abs(position.z - expected.z) < 0.25 &&
           std::abs(position.y - expected.y) <= 0.75;
}

class AutoCrystal final : public Module {
public:
    AutoCrystal()
        : Module({kOwner,
                  "AutoCrystal",
                  ModuleCategory::Combat,
                  "Places confirmed end crystals and attacks useful crystals near targets.",
                  false,
                  {"acrystal"}}),
          range_(decimal("range", "Range", 4.0, 1.0, 6.0, 0.05)),
          autoPlace_(toggle("auto_place", "Auto-place Crystals", true)),
          heldOnly_(toggle("held_crystal_only", "Held Crystal Only", false)),
          placeObsidian_(toggle("auto_place_obsidian", "Auto-place Obsidian", false)),
          esp_(toggle("esp", "ESP", false)), safeMode_(toggle("safe_mode", "Safe Mode", true)),
          stopWhenEating_(toggle("stop_when_eating", "Stop When Eating", true)),
          face_(choice("face_crystals", "Face Crystals", {"Off", "Server-Side", "Client-Side", "Packet Spam"}, "Off")),
          checkLos_(toggle("check_los", "Check Line of Sight", true)),
          onlyOwnPlaced_(toggle("only_own_placed", "Only explode your own placed crystals", false)) {
        range_.setHint("Maximum distance from your eyes to the interaction point");
        safeMode_.setHint("Require favourable estimated damage and reject potentially lethal self damage. "
                          "Estimates do not include armour or server damage modifiers.");
        checkLos_.setHint("Require an unobstructed path to the placement or attack point");
        onlyOwnPlaced_.setHint(
            "Match new crystal spawns to recent local placements; ownership is inferred from position");
        setForm("Waits for obsidian and crystal spawn confirmations. Only obsidian and bedrock support crystals; "
                "both blocks above the base must be air. Silent item switches restore the original slot.",
                false);
        onLateClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (rotation_.apply(event.context(), kOwner, packet)) {
                event.markModified();
            }
        });
        onLateClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (packet.mTransactionType == InventoryTransactionType::ItemUse && packet.mActionType == 0 &&
                itemIdentifier(packet.mItemInHand) == kCrystal) {
                record(event.context(), {packet.mBlockPosition.x, packet.mBlockPosition.y, packet.mBlockPosition.z});
            }
        });
        onLateClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            const auto &use = packet.mItemUseTransaction;
            if (packet.mHasItemUseTransaction && use.mActionType == 0 && itemIdentifier(use.mItemInHand) == kCrystal) {
                record(event.context(), {use.mBlockPosition.x, use.mBlockPosition.y, use.mBlockPosition.z});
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
        rotation_.reset(context, kOwner);
        planned_.reset();
        nextSearch_ = {};
    }

    void onTick(ModuleContext &context) override {
        if (!activePlayer(context)) {
            reset(context);
            return;
        }
        observe(context);
        if (context.automation().blinking || (stopWhenEating_.value() && context.automation().eating)) {
            rotation_.reset(context, kOwner);
            return;
        }
        if (context.inventory().pending() || Clock::now() - context.automation().lastPlace < kActionDelay) {
            return;
        }
        const auto victims = targets(context, range_.value() + kBlastRadius);
        if (victims.empty()) {
            rotation_.reset(context, kOwner);
            return;
        }
        if (attack_) {
            return;
        }
        if (const auto *crystal = bestAttack(context, victims)) {
            attack(context, *crystal);
            return;
        }
        if (placement_ && placement_->phase != Phase::NeedCrystal) {
            return;
        }
        if (!autoPlace_.value() || (heldOnly_.value() && itemIdentifier(context.inventory().heldItem()) != kCrystal)) {
            rotation_.reset(context, kOwner);
            return;
        }
        const auto crystalSlot = item(context, kCrystal);
        if (!crystalSlot) {
            rotation_.reset(context, kOwner);
            return;
        }
        if (placement_) {
            const auto base = placement_->base;
            const auto hit = interaction(context, base, range_.value(), checkLos_.value());
            if (!validSpace(context, base, false) || !hit || !useful(context, spawnPoint(base), victims)) {
                placement_.reset();
                rotation_.reset(context, kOwner);
                return;
            }
            placeCrystal(context, base, *hit, *crystalSlot);
            return;
        }
        if (Clock::now() < nextSearch_) {
            return;
        }
        if (!planned_) {
            planned_ = bestPlacement(context, victims);
        }
        if (!planned_) {
            nextSearch_ = Clock::now() + kActionDelay;
            rotation_.reset(context, kOwner);
            return;
        }
        auto &candidate = *planned_;
        const auto currentHit = candidate.needsBase
                                    ? support(context, candidate.base, range_.value(), checkLos_.value())
                                    : interaction(context, candidate.base, range_.value(), checkLos_.value());
        if (!validSpace(context, candidate.base, candidate.needsBase) || !currentHit ||
            !useful(context, spawnPoint(candidate.base), victims)) {
            planned_.reset();
            rotation_.reset(context, kOwner);
            return;
        }
        candidate.hit = *currentHit;
        if (candidate.needsBase) {
            const auto obsidianSlot = item(context, kObsidian);
            if (!obsidianSlot) {
                rotation_.reset(context, kOwner);
                return;
            }
            if (rotation_.prepare(context, kOwner, toCombatVec(candidate.hit.point()), face_.value()) &&
                click(context, *obsidianSlot, candidate.hit, kObsidian)) {
                placement_ = PendingPlacement{candidate.base, Phase::WaitObsidian, Clock::now()};
                planned_.reset();
                rotation_.reset(context, kOwner);
            }
        } else {
            placeCrystal(context, candidate.base, candidate.hit, *crystalSlot);
        }
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        if (!esp_.value()) {
            return;
        }
        for (const auto &[id, entity] : context.world().entities()) {
            if (!isCrystal(entity) || isDead(entity)) {
                continue;
            }
            auto &marker = canvas.text(std::to_string(id), entity.uniqueId != 0 ? Vector3f{} : entity.position,
                                       "\xE2\x96\x88", argb(186, 85, 255, 127));
            marker.scale = 5.0f;
            if (entity.uniqueId != 0) {
                marker.attachedTo = entity.uniqueId;
            }
        }
    }

private:
    enum class Phase { WaitObsidian, NeedCrystal, WaitSpawn };

    struct PendingPlacement {
        BlockPos base;
        Phase phase;
        Clock::time_point since;
    };

    struct PendingAttack {
        uint64_t id;
        Clock::time_point since;
    };

    struct Ticket {
        BlockPos base;
        Clock::time_point expires;
        std::set<uint64_t> previous;
    };

    struct Candidate {
        BlockPos base;
        BlockSupport hit;
        bool needsBase = false;
        double priority = 0.0;
    };

    struct Failure {
        BlockPos base;
        Clock::time_point until;
    };

    void reset(ModuleContext &context) {
        rotation_.reset(context, kOwner);
        placement_.reset();
        planned_.reset();
        attack_.reset();
        tickets_.clear();
        owned_.clear();
        failures_.clear();
        attackFailures_.clear();
        nextSearch_ = {};
    }

    void record(ModuleContext &context, const BlockPos &base) {
        if (!validBase(context.blocks().blockAt(base.x, base.y, base.z))) {
            return;
        }
        if (std::any_of(tickets_.begin(), tickets_.end(), [&](const Ticket &ticket) {
                return ticket.base == base;
            })) {
            return;
        }
        Ticket ticket{base, Clock::now() + confirmationTimeout(context), {}};
        for (const auto &[id, entity] : context.world().entities()) {
            if (isCrystal(entity)) {
                ticket.previous.insert(id);
            }
        }
        if (tickets_.size() >= kMaximumTickets) {
            tickets_.erase(tickets_.begin());
        }
        tickets_.push_back(std::move(ticket));
    }

    void observe(ModuleContext &context) {
        const auto now = Clock::now();
        for (auto id = owned_.begin(); id != owned_.end();) {
            const auto *entity = context.world().entity(*id);
            if (entity == nullptr || !isCrystal(*entity) || isDead(*entity)) {
                id = owned_.erase(id);
            } else {
                ++id;
            }
        }
        for (auto ticket = tickets_.begin(); ticket != tickets_.end();) {
            bool found = false;
            for (const auto &[id, entity] : context.world().entities()) {
                if (isCrystal(entity) && !isDead(entity) && ticket->previous.count(id) == 0 && owned_.count(id) == 0 &&
                    aboveBase(entity, ticket->base)) {
                    owned_.insert(id);
                    found = true;
                    break;
                }
            }
            if (found || now >= ticket->expires) {
                ticket = tickets_.erase(ticket);
            } else {
                ++ticket;
            }
        }
        failures_.erase(std::remove_if(failures_.begin(), failures_.end(),
                                       [now](const Failure &failure) {
                                           return failure.until <= now;
                                       }),
                        failures_.end());
        for (auto failure = attackFailures_.begin(); failure != attackFailures_.end();) {
            if (failure->second <= now || context.world().entity(failure->first) == nullptr) {
                failure = attackFailures_.erase(failure);
            } else {
                ++failure;
            }
        }
        if (attack_) {
            const auto *entity = context.world().entity(attack_->id);
            if (entity == nullptr || isDead(*entity)) {
                attack_.reset();
            } else if (now - attack_->since >= confirmationTimeout(context)) {
                attackFailures_[attack_->id] = now + std::chrono::seconds{1};
                attack_.reset();
            }
        }
        if (!placement_) {
            return;
        }
        const auto base = placement_->base;
        bool confirmed = false;
        if (placement_->phase == Phase::WaitObsidian && validBase(context.blocks().blockAt(base.x, base.y, base.z))) {
            placement_->phase = Phase::NeedCrystal;
            placement_->since = now;
        } else if (placement_->phase == Phase::WaitSpawn) {
            for (const auto &[id, entity] : context.world().entities()) {
                if (isCrystal(entity) && !isDead(entity) && aboveBase(entity, base)) {
                    confirmed = true;
                    break;
                }
            }
        }
        if (confirmed || now - placement_->since >= confirmationTimeout(context)) {
            if (!confirmed) {
                failures_.push_back({base, now + std::chrono::seconds{2}});
            }
            placement_.reset();
            rotation_.reset(context, kOwner);
        }
    }

    std::optional<CombatVec> attackPoint(ModuleContext &context, const Entity &crystal) const {
        const auto position = toCombatVec(crystal.position);
        constexpr std::array<CombatVec, 6> offsets{{{-0.95, 1.0, 0.0},
                                                    {0.95, 1.0, 0.0},
                                                    {0.0, 1.0, -0.95},
                                                    {0.0, 1.0, 0.95},
                                                    {0.0, 0.05, 0.0},
                                                    {0.0, 1.95, 0.0}}};
        std::optional<CombatVec> best;
        double nearest = range_.value() * range_.value();
        for (const auto &offset : offsets) {
            const auto point = position + offset;
            const double distance = distanceSquared(eye(context), point);
            if (distance <= nearest && (!checkLos_.value() || explosionPathClear(context, eye(context), point))) {
                best = point;
                nearest = distance;
            }
        }
        return best;
    }

    bool useful(ModuleContext &context, const CombatVec &point, const std::vector<const Entity *> &victims) const {
        return worthwhile(context, score(context, point, kBlastRadius, victims), safeMode_.value());
    }

    const Entity *bestAttack(ModuleContext &context, const std::vector<const Entity *> &victims) const {
        const Entity *best = nullptr;
        double bestScore = -std::numeric_limits<double>::infinity();
        for (const auto &[id, entity] : context.world().entities()) {
            if (!isCrystal(entity) || isDead(entity) || attackFailures_.count(id) != 0 ||
                (onlyOwnPlaced_.value() && owned_.count(id) == 0)) {
                continue;
            }
            const auto point = attackPoint(context, entity);
            if (!point) {
                continue;
            }
            const auto estimate = score(context, toCombatVec(entity.position), kBlastRadius, victims);
            if (worthwhile(context, estimate, safeMode_.value()) &&
                (estimate.value(safeMode_.value()) > bestScore ||
                 (estimate.value(safeMode_.value()) == bestScore && best != nullptr && id < best->runtimeId))) {
                best = &entity;
                bestScore = estimate.value(safeMode_.value());
            }
        }
        return best;
    }

    bool validSpace(ModuleContext &context, const BlockPos &base, bool needsBase) const {
        const auto height = context.blocks().heightRange(context.world().player().dimensionId);
        if (base.y < height.minimumY() || base.y + 2 > height.maximumY()) {
            return false;
        }
        const auto block = context.blocks().blockAt(base.x, base.y, base.z);
        if (needsBase ? !air(block) : !validBase(block)) {
            return false;
        }
        if (!air(context.blocks().blockAt(base.x, base.y + 1, base.z)) ||
            !air(context.blocks().blockAt(base.x, base.y + 2, base.z)) || occupied(context, blockVolume(base, 2.0))) {
            return false;
        }
        return !std::any_of(failures_.begin(), failures_.end(), [&](const Failure &failure) {
            return failure.base == base;
        });
    }

    std::optional<Candidate> bestPlacement(ModuleContext &context, const std::vector<const Entity *> &victims) const {
        std::vector<Candidate> candidates;
        const auto origin = eye(context);
        const int radius = static_cast<int>(std::ceil(range_.value())) + 1;
        const BlockPos at{static_cast<int>(std::floor(origin.x)), static_cast<int>(std::floor(origin.y)),
                          static_cast<int>(std::floor(origin.z))};
        const bool canBuild = placeObsidian_.value() && item(context, kObsidian).has_value();
        for (int x = at.x - radius; x <= at.x + radius; ++x) {
            for (int y = at.y - radius; y <= at.y + radius; ++y) {
                for (int z = at.z - radius; z <= at.z + radius; ++z) {
                    const BlockPos base{x, y, z};
                    if (!reachable(context, centre(base), range_.value() + 0.9)) {
                        continue;
                    }
                    const auto block = context.blocks().blockAt(x, y, z);
                    const bool needsBase = !validBase(block);
                    if ((needsBase && !canBuild) || !validSpace(context, base, needsBase)) {
                        continue;
                    }
                    const auto hit = needsBase ? support(context, base, range_.value(), checkLos_.value())
                                               : interaction(context, base, range_.value(), checkLos_.value());
                    if (!hit) {
                        continue;
                    }
                    double priority = std::numeric_limits<double>::max();
                    for (const auto *victim : victims) {
                        priority =
                            std::min(priority, distanceSquared(spawnPoint(base), toCombatVec(victim->feetPosition())));
                    }
                    candidates.push_back({base, *hit, needsBase, priority});
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
            if (a.needsBase != b.needsBase) {
                return !a.needsBase;
            }
            if (a.priority != b.priority) {
                return a.priority < b.priority;
            }
            return std::array{a.base.x, a.base.y, a.base.z} < std::array{b.base.x, b.base.y, b.base.z};
        });
        std::optional<Candidate> best;
        double bestScore = -std::numeric_limits<double>::infinity();
        size_t evaluated = 0;
        for (const auto &candidate : candidates) {
            if (++evaluated > 16) {
                break;
            }
            const auto estimate = score(context, spawnPoint(candidate.base), kBlastRadius, victims);
            if (worthwhile(context, estimate, safeMode_.value()) && estimate.value(safeMode_.value()) > bestScore) {
                best = candidate;
                bestScore = estimate.value(safeMode_.value());
            }
        }
        return best;
    }

    void placeCrystal(ModuleContext &context, const BlockPos &base, const BlockSupport &hit, int slot) {
        if (!rotation_.prepare(context, kOwner, toCombatVec(hit.point()), face_.value())) {
            return;
        }
        if (click(context, slot, hit, kCrystal)) {
            record(context, base);
            placement_ = PendingPlacement{base, Phase::WaitSpawn, Clock::now()};
            planned_.reset();
            rotation_.reset(context, kOwner);
        }
    }

    void attack(ModuleContext &context, const Entity &crystal) {
        const auto point = attackPoint(context, crystal);
        if (!point || !rotation_.prepare(context, kOwner, *point, face_.value())) {
            return;
        }
        auto &inventory = context.inventory();
        const int slot = inventory.selectedSlot();
        if (slot < 0 || slot >= Inventory::kHotbarSize || inventory.pending()) {
            return;
        }
        const auto offset = *point - toCombatVec(crystal.position);
        context.sendToServer(attackTransaction(
            crystal.runtimeId, slot, inventory.heldItem(), context.world().player().position,
            {static_cast<float>(offset.x), static_cast<float>(offset.y), static_cast<float>(offset.z)}));
        swingArm(context);
        registerClick(context, false);
        context.automation().lastPlace = Clock::now();
        attack_ = PendingAttack{crystal.runtimeId, Clock::now()};
        rotation_.reset(context, kOwner);
    }

    DecimalSetting &range_;
    ToggleSetting &autoPlace_;
    ToggleSetting &heldOnly_;
    ToggleSetting &placeObsidian_;
    ToggleSetting &esp_;
    ToggleSetting &safeMode_;
    ToggleSetting &stopWhenEating_;
    ChoiceSetting &face_;
    ToggleSetting &checkLos_;
    ToggleSetting &onlyOwnPlaced_;
    Rotation rotation_;
    std::optional<PendingPlacement> placement_;
    std::optional<Candidate> planned_;
    std::optional<PendingAttack> attack_;
    std::vector<Ticket> tickets_;
    std::set<uint64_t> owned_;
    std::vector<Failure> failures_;
    std::map<uint64_t, Clock::time_point> attackFailures_;
    Clock::time_point nextSearch_{};
};

SOLAR_MODULE(AutoCrystal);

}
}
