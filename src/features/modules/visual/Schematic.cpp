#include "solar/core/ChatStyle.h"
#include "solar/game/schematic/Schematic.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Combat.h"
#include "solar/game/world/Entity.h"
#include "solar/game/world/Movement.h"
#include "solar/game/world/World.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/form/MenuForm.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/SchematicPlacements.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/AddActorPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/TextPacket.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr int kDefaultMaximumLayer = 384;
constexpr double kMinimumRadius = 16.0;
constexpr double kMaximumRadius = 128.0;
constexpr double kRadiusStep = 8.0;
constexpr double kTargetRange = 32.0;
constexpr double kTargetStep = 0.05;
constexpr int64_t kStatusRefresh = 20;
constexpr float kHitbox = 0.001f;
constexpr int kMaterialsPage = 12;
constexpr float kEyeHeight = 1.62f;
const std::string kEntityType = "solar:schematic_section";
const std::string kMaterialsTag = "solar_schematic_materials|";
const std::string kFormTitle = "Solar";
const std::vector<std::string> kLayerModes = {"all", "single", "below"};
const std::vector<std::string> kLayerModeNames = {SOLAR_TEXT("All layers"), SOLAR_TEXT("Single layer"),
                                                    SOLAR_TEXT("Up to selected layer")};

std::string noModelMessage(const ModuleContext &context) {
    return chat::red() + tr(context, "Import a schematic on the Solar website or app, then rejoin.");
}

std::vector<std::string> translated(const ModuleContext &context, const std::vector<std::string> &names) {
    std::vector<std::string> result;
    for (const auto &name : names) {
        result.push_back(tr(context, name));
    }
    return result;
}

std::string normalizeLayerMode(const std::string &mode) {
    for (const auto &candidate : kLayerModes) {
        if (candidate.size() == mode.size() &&
            std::equal(candidate.begin(), candidate.end(), mode.begin(), [](char left, char right) {
                return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
            })) {
            return candidate;
        }
    }
    return kLayerModes.front();
}

size_t layerModeIndex(const std::string &mode) {
    const auto normalized = normalizeLayerMode(mode);
    for (size_t index = 0; index < kLayerModes.size(); ++index) {
        if (kLayerModes[index] == normalized) {
            return index;
        }
    }
    return 0;
}

int clampLayer(int layer, int32_t height) {
    return std::min(std::max(layer, 1), std::max(static_cast<int>(height), 1));
}

int32_t skinIdFor(const std::string &mode) {
    const auto normalized = normalizeLayerMode(mode);
    if (normalized == "single") {
        return 1;
    }
    if (normalized == "below") {
        return 2;
    }
    return 0;
}

SchematicVec floorPosition(double x, double y, double z) {
    return {static_cast<int32_t>(std::floor(x)), static_cast<int32_t>(std::floor(y)),
            static_cast<int32_t>(std::floor(z))};
}

std::string formatted(const char *format, int value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), format, value);
    return buffer;
}

EntityDataEntry intEntry(int32_t id, int32_t value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = value;
    return entry;
}

EntityDataEntry floatEntry(int32_t id, float value) {
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    entry.mFloatValue = value;
    return entry;
}

struct SectionEntity {
    uint64_t runtimeId = 0;
    SchematicPoint position{};
    float yaw = 0.0f;
    int32_t skinId = 0;
    int32_t mark = 0;
};

class Schematic final : public Module {
public:
    Schematic()
        : Module({"schematic", "Schematic", ModuleCategory::Visual,
                  "Shows nearby blocks from the imported schematic.\n" + chat::gray() +
                      "View build materials with .schematic materials.",
                  false, {"schem"}}),
          radius_(decimal("radius", "Render Radius", 64.0, kMinimumRadius, kMaximumRadius, kRadiusStep)),
          layerMode_(choice("layer_mode", "Layers", kLayerModes, kLayerModes.front())),
          layer_(integer("layer", "Selected layer", 1, 1, kDefaultMaximumLayer)) {
        setUsages({"place", "confirm", "cancel", "layer <up|down>", "layer <value>", "layermode <all|single|below>",
                   "materials"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &event) {
            if (handleInput(event.context(), packet)) {
                event.markModified();
            }
        });
        onClientPacket<InventoryTransactionPacket>([this](InventoryTransactionPacket &packet, PacketEvent &event) {
            if (handleTransaction(event.context(), packet)) {
                event.cancel();
            }
        });
    }

    void onEnable(ModuleContext &context) override {
        if (model(context) == nullptr) {
            context.message(noModelMessage(context));
            if (auto *host = context.moduleHost()) {
                host->setEnabled(*this, false);
            }
            return;
        }
        const auto *loaded = ensureScope(context);
        if (loaded != nullptr && !placed_ && !previewing_) {
            startPlacement(context, SchematicAnchor::Origin);
        }
    }

    void onDisable(ModuleContext &context) override {
        cancelPlacement(context);
        despawnSections(context);
    }

    void onTick(ModuleContext &context) override {
        const auto *loaded = ensureScope(context);
        int32_t dimension = previewing_ ? previewDimension_ : dimension_;
        if (previewing_) {
            sendStatus(context, false);
        }
        const auto &player = context.world().player();
        if (loaded == nullptr || !player.initialized || (!placed_ && !previewing_) || dimension != player.dimensionId) {
            despawnSections(context);
            return;
        }
        const auto placement = previewing_ ? preview_ : placement_;
        const auto local = placement.localPosition(
            {player.position.x, player.position.y - kEyeHeight, player.position.z});
        const auto visible = loaded->visibleSections(local, radius_.value());
        const auto mode = normalizeLayerMode(layerMode_.value());
        const int32_t mark = std::max(clampLayer(layer_.value(), loaded->size[1]) - 1, 0);
        reconcileSections(context, visible, placement, skinIdFor(mode), mark);
    }

    bool onForm(ModuleContext &context) override {
        if (model(context) == nullptr) {
            context.message(noModelMessage(context));
            return true;
        }
        showSettings(context);
        return true;
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        const auto &action = arguments.front();
        if (action == "place") {
            if (!startPlacement(context, SchematicAnchor::Origin)) {
                context.message(noModelMessage(context));
                return true;
            }
            if (auto *host = context.moduleHost()) {
                host->setEnabled(*this, true);
            }
            context.message(chat::code('6') + tr(context, "Placement mode started.") + " " + chat::gray() +
                            trf(context, "{0} to confirm, {1} to rotate, {2} to cancel.",
                                {chat::code('f') + tr(context, "Use") + chat::gray(),
                                 chat::code('f') + tr(context, "attack") + chat::gray(),
                                 chat::code('f') + tr(context, "Sneak+Use") + chat::gray()}));
            return true;
        }
        if (action == "confirm") {
            if (!confirmPlacement(context)) {
                context.message(chat::red() + tr(context, "No schematic placement is in progress."));
                return true;
            }
            context.message(chat::green() + tr(context, "Schematic anchored."));
            return true;
        }
        if (action == "cancel") {
            if (!cancelPlacement(context)) {
                context.message(chat::red() + tr(context, "No schematic placement is in progress."));
                return true;
            }
            context.message(chat::gray() + tr(context, "Schematic placement cancelled."));
            return true;
        }
        if (action == "layer" && arguments.size() >= 2) {
            const auto &value = arguments[1];
            if (value == "up") {
                setLayer(context, layer_.value() + 1);
            } else if (value == "down") {
                setLayer(context, layer_.value() - 1);
            } else {
                try {
                    size_t used = 0;
                    const int layer = std::stoi(value, &used);
                    if (used != value.size()) {
                        return false;
                    }
                    setLayer(context, layer);
                } catch (const std::exception &) {
                    return false;
                }
            }
            return true;
        }
        if (action == "layermode" && arguments.size() >= 2) {
            setSetting(context, layerMode_, normalizeLayerMode(arguments[1]));
            context.message(chat::code('6') + tr(context, "Schematic layers:") + " " + chat::code('f') +
                            tr(context, kLayerModeNames[layerModeIndex(layerMode_.value())]));
            return true;
        }
        if (action == "materials") {
            if (model(context) == nullptr) {
                context.message(noModelMessage(context));
                return true;
            }
            sendMaterials(context, 0);
            return true;
        }
        return false;
    }

private:
    static const SchematicModel *model(ModuleContext &context) {
        const auto loaded = context.schematic();
        return loaded == nullptr ? nullptr : loaded->model.get();
    }

    static int maximumLayer(ModuleContext &context) {
        if (const auto *loaded = model(context)) {
            return std::max(static_cast<int>(loaded->size[1]), 1);
        }
        return kDefaultMaximumLayer;
    }

    void setSetting(ModuleContext &context, SettingBase &setting, const std::string &value) {
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, setting, value);
        }
    }

    void setLayer(ModuleContext &context, int layer) {
        const auto *loaded = model(context);
        if (loaded == nullptr) {
            context.message(noModelMessage(context));
            return;
        }
        setSetting(context, layer_, std::to_string(clampLayer(layer, loaded->size[1])));
        if (normalizeLayerMode(layerMode_.value()) == "all") {
            setSetting(context, layerMode_, "single");
        }
        context.message(chat::code('6') + tr(context, "Schematic layer:") + " " + chat::code('f') +
                        std::to_string(layer_.value()) + " " + chat::gray() + "(" +
                        tr(context, kLayerModeNames[layerModeIndex(layerMode_.value())]) + ")");
    }

    std::string scopeOf(ModuleContext &context, const SchematicModel *loaded) const {
        if (loaded == nullptr) {
            return {};
        }
        return context.serverAddress() + "|" + loaded->identity;
    }

    const SchematicModel *ensureScope(ModuleContext &context) {
        const auto *loaded = model(context);
        const auto scope = scopeOf(context, loaded);
        if (loaded != model_ || scope != scope_) {
            despawnSections(context);
            restorePlacement(context, loaded, scope);
        }
        return loaded;
    }

    void restorePlacement(ModuleContext &context, const SchematicModel *loaded, const std::string &scope) {
        const auto stored = scope.empty() ? std::nullopt : context.schematicPlacements().find(scope);
        model_ = loaded;
        scope_ = scope;
        previewing_ = false;
        placed_ = stored.has_value() && loaded != nullptr;
        if (placed_) {
            placement_.origin = stored->origin;
            placement_.rotation = static_cast<SchematicRotation>(stored->rotation & 3);
            placement_.anchor = static_cast<SchematicAnchor>(stored->anchor);
            dimension_ = stored->dimension;
        }
    }

    void savePlacement(ModuleContext &context) {
        StoredSchematicPlacement stored;
        stored.origin = placement_.origin;
        stored.rotation = static_cast<uint8_t>(placement_.rotation);
        stored.anchor = static_cast<uint8_t>(placement_.anchor);
        stored.dimension = dimension_;
        try {
            context.schematicPlacements().store(scope_, stored);
        } catch (const std::exception &) {
        }
    }

    static std::optional<SchematicVec> target(ModuleContext &context) {
        const auto &player = context.world().player();
        const auto direction = lookDirection(player.yaw, player.pitch);
        const auto &eye = player.position;
        auto previous = floorPosition(eye.x, eye.y, eye.z);
        for (double travelled = kTargetStep; travelled <= kTargetRange; travelled += kTargetStep) {
            const auto position = floorPosition(eye.x + direction.x * travelled, eye.y + direction.y * travelled,
                                                eye.z + direction.z * travelled);
            if (position == previous) {
                continue;
            }
            const auto entered = previous;
            previous = position;
            const auto name = blockNameAt(context.blocks(), position[0], position[1], position[2]);
            if (name && *name != "minecraft:air") {
                return entered;
            }
        }
        return std::nullopt;
    }

    static SchematicVec feet(ModuleContext &context) {
        const auto &position = context.world().player().position;
        return floorPosition(position.x, position.y - kEyeHeight, position.z);
    }

    bool startPlacement(ModuleContext &context, SchematicAnchor anchor) {
        const auto *loaded = ensureScope(context);
        if (loaded == nullptr) {
            return false;
        }
        const auto aimed = target(context);
        preview_ = SchematicPlacement::create(placement_.rotation, anchor, aimed ? *aimed : feet(context), loaded->size);
        previewDimension_ = context.world().player().dimensionId;
        previewing_ = true;
        status_.clear();
        sendStatus(context, true);
        return true;
    }

    void setPlacement(ModuleContext &context, const SchematicPlacement &placement) {
        if (ensureScope(context) == nullptr) {
            return;
        }
        placement_ = placement;
        dimension_ = context.world().player().dimensionId;
        placed_ = true;
        previewing_ = false;
        savePlacement(context);
        sendStatus(context, true);
    }

    bool confirmPlacement(ModuleContext &context) {
        if (!previewing_ || model_ == nullptr) {
            return false;
        }
        placement_ = preview_;
        dimension_ = previewDimension_;
        placed_ = true;
        previewing_ = false;
        savePlacement(context);
        sendStatus(context, true);
        return true;
    }

    bool cancelPlacement(ModuleContext &context) {
        const bool previewing = previewing_;
        previewing_ = false;
        if (previewing) {
            sendStatus(context, true);
        }
        return previewing;
    }

    void rotatePlacement(bool clockwise) {
        if (!previewing_ || model_ == nullptr) {
            return;
        }
        const auto anchored = preview_.anchorTarget(model_->size);
        const auto rotation = clockwise ? rotateRight(preview_.rotation) : rotateLeft(preview_.rotation);
        preview_ = SchematicPlacement::create(rotation, preview_.anchor, anchored, model_->size);
    }

    void aimPreview(ModuleContext &context) {
        const auto aimed = target(context);
        if (!aimed || !previewing_ || model_ == nullptr) {
            return;
        }
        preview_ = SchematicPlacement::create(preview_.rotation, preview_.anchor, *aimed, model_->size);
        previewDimension_ = context.world().player().dimensionId;
    }

    void sendStatus(ModuleContext &context, bool force) {
        std::string text = " ";
        if (previewing_ && model_ != nullptr) {
            const auto anchored = preview_.anchorTarget(model_->size);
            text = chat::code('6') + "Schematic " + chat::gray() + std::to_string(anchored[0]) + " " +
                   std::to_string(anchored[1]) + " " + std::to_string(anchored[2]) + " \xE2\x80\xA2 " +
                   formatted("%d", rotationDegrees(preview_.rotation)) + "\xC2\xB0  " + chat::code('f') +
                   tr(context, "Use: confirm  Attack: rotate  Sneak+Use: cancel");
        }
        const int64_t tick = context.world().player().tick;
        if (!force && text == status_ && tick - statusTick_ < kStatusRefresh) {
            return;
        }
        if (text == " " && status_.empty()) {
            return;
        }
        status_ = text == " " ? std::string() : text;
        statusTick_ = tick;
        TextPacket packet;
        packet.mType = TextPacket::Type::JukeboxPopup;
        packet.mMessage = text;
        packet.mNeedsTranslation = false;
        context.sendToPlayer(packet);
    }

    void applyControls(ModuleContext &context, bool rotate, bool confirm) {
        if (rotate) {
            rotatePlacement(!sneaking_);
        }
        if (confirm) {
            if (sneaking_) {
                cancelPlacement(context);
            } else {
                confirmPlacement(context);
            }
        }
        sendStatus(context, rotate || confirm);
    }

    bool handleInput(ModuleContext &context, PlayerAuthInputPacket &input) {
        sneaking_ = input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::Sneaking));
        if (!previewing_ || model_ == nullptr) {
            return false;
        }
        aimPreview(context);
        bool rotate = input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::MissedSwing));
        if (!input.mPlayerActions.empty()) {
            for (const auto &action : input.mPlayerActions) {
                if (action.mAction == PlayerActionType::StartBreak ||
                    action.mAction == PlayerActionType::DimensionChangeRequestOrCreativeDestroyBlock) {
                    rotate = true;
                    break;
                }
            }
            input.mPlayerActions.clear();
            removeInputFlag(input, PlayerAuthInputData::PerformBlockActions);
        }
        if (rotate) {
            removeInputFlag(input, PlayerAuthInputData::MissedSwing);
        }
        bool confirm = false;
        if (input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformItemInteraction))) {
            const auto kind = input.mItemUseTransaction.mActionType;
            if (kind == static_cast<int32_t>(BlockUseKind::ClickBlock) ||
                kind == static_cast<int32_t>(BlockUseKind::ClickAir)) {
                confirm = true;
            } else {
                rotate = true;
            }
            input.mHasItemUseTransaction = false;
            input.mItemUseTransaction = {};
            removeInputFlag(input, PlayerAuthInputData::PerformItemInteraction);
        }
        applyControls(context, rotate, confirm);
        return true;
    }

    bool handleTransaction(ModuleContext &context, const InventoryTransactionPacket &packet) {
        if (!previewing_ || model_ == nullptr) {
            return false;
        }
        if (packet.mTransactionType == InventoryTransactionType::ItemUseOnEntity) {
            applyControls(context, packet.mActionType == 1, packet.mActionType == 0);
            return true;
        }
        if (packet.mTransactionType == InventoryTransactionType::ItemUse) {
            const bool click = packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickBlock) ||
                               packet.mActionType == static_cast<int32_t>(BlockUseKind::ClickAir);
            applyControls(context, !click, click);
            return true;
        }
        return false;
    }

    uint64_t sectionRuntimeId(ModuleContext &context, int32_t variant) const {
        const uint64_t self = context.world().player().runtimeId;
        uint64_t id = (uint64_t{1} << 47) | (static_cast<uint64_t>(variant) << 24) | (self & 0xffffff);
        while (id == self) {
            ++id;
        }
        return id;
    }

    void despawnSections(ModuleContext &context) {
        for (const auto &[variant, section] : sections_) {
            RemoveActorPacket remove;
            remove.mUniqueActorId = static_cast<int64_t>(section.runtimeId);
            context.sendToPlayer(remove);
        }
        sections_.clear();
    }

    void reconcileSections(ModuleContext &context, const std::vector<const SchematicSection *> &visible,
                           const SchematicPlacement &placement, int32_t skinId, int32_t mark) {
        const float yaw = placement.yaw();
        std::map<int32_t, bool> wanted;
        for (const auto *section : visible) {
            wanted[section->variant] = true;
            SchematicPoint center{};
            SchematicPoint size{};
            section->renderBounds(center, size);
            const auto position = placement.renderPosition(center);
            const Vector3f location{position[0], position[1], position[2]};
            auto found = sections_.find(section->variant);
            if (found == sections_.end()) {
                SectionEntity state{sectionRuntimeId(context, section->variant), position, yaw, skinId, mark};
                AddActorPacket actor;
                actor.mUniqueActorId = static_cast<int64_t>(state.runtimeId);
                actor.mRuntimeActorId = static_cast<int64_t>(state.runtimeId);
                actor.mIdentifier = kEntityType;
                actor.mPosition = location;
                actor.mRotation = {yaw, yaw};
                actor.mHeadRotation = yaw;
                actor.mMetadata.mEntries = {intEntry(kEntityVariantKey, section->variant),
                                            intEntry(kEntitySkinIdKey, skinId), intEntry(kEntityMarkVariantKey, mark),
                                            floatEntry(kEntityWidthKey, kHitbox), floatEntry(kEntityHeightKey, kHitbox)};
                context.sendToPlayer(actor);
                sections_.emplace(section->variant, state);
                continue;
            }
            auto &state = found->second;
            if (state.position != position || state.yaw != yaw) {
                state.position = position;
                state.yaw = yaw;
                MoveActorAbsolutePacket move;
                move.mRuntimeActorId = static_cast<int64_t>(state.runtimeId);
                move.mPosition = location;
                move.mRotation = {0.0f, yaw, 0.0f};
                move.mTeleported = true;
                move.mForceMove = true;
                context.sendToPlayer(move);
            }
            if (state.skinId != skinId || state.mark != mark) {
                state.skinId = skinId;
                state.mark = mark;
                SetActorDataPacket data;
                data.mRuntimeActorId = static_cast<int64_t>(state.runtimeId);
                data.mMetadata.mEntries = {intEntry(kEntitySkinIdKey, skinId), intEntry(kEntityMarkVariantKey, mark)};
                context.sendToPlayer(data);
            }
        }
        for (auto entry = sections_.begin(); entry != sections_.end();) {
            if (wanted.count(entry->first) != 0) {
                ++entry;
                continue;
            }
            RemoveActorPacket remove;
            remove.mUniqueActorId = static_cast<int64_t>(entry->second.runtimeId);
            context.sendToPlayer(remove);
            entry = sections_.erase(entry);
        }
    }

    void sendMaterials(ModuleContext &context, int page) {
        const auto *loaded = model(context);
        const auto materials = loaded == nullptr ? std::vector<SchematicMaterial>{} : loaded->materials();
        const int pages = std::max((static_cast<int>(materials.size()) + kMaterialsPage - 1) / kMaterialsPage, 1);
        page = std::min(std::max(page, 0), pages - 1);
        std::string body = trf(context, "Whole schematic \xC2\xB7 {0} material types",
                               {std::to_string(materials.size())}) +
                           "\n" + tr(context, "Build items, before crafting. Inventory is not subtracted.") + "\n\n";
        const size_t start = static_cast<size_t>(page * kMaterialsPage);
        const size_t end = std::min(start + kMaterialsPage, materials.size());
        for (size_t index = start; index < end; ++index) {
            const auto &material = materials[index];
            const std::string prefix = "minecraft:";
            auto name = material.name.compare(0, prefix.size(), prefix) == 0 ? material.name.substr(prefix.size())
                                                                            : material.name;
            std::replace(name.begin(), name.end(), '_', ' ');
            if (material.metadata != 0) {
                name += " (" + std::to_string(material.metadata) + ")";
            }
            body += chat::code('f') + name + " " + chat::code('6') + "\xC3\x97 " + std::to_string(material.count);
            if (material.stackSize > 1 && material.count >= material.stackSize) {
                body += " " + chat::gray() + "(" + std::to_string(material.count / material.stackSize) + " \xC3\x97 " +
                        std::to_string(material.stackSize) + " + " +
                        std::to_string(material.count % material.stackSize) + ")";
            } else if (material.stackSize == 0) {
                body += " " + chat::gray() + "(" + tr(context, "block total") + ")";
            }
            body += "\n\n";
        }
        if (materials.empty()) {
            body += tr(context, "No schematic materials loaded.") + "\n";
        }
        MenuForm form(kMaterialsTag + tr(context, "Schematic materials") + " \xC2\xB7 " +
                      std::to_string(page + 1) + "/" + std::to_string(pages));
        form.body(body);
        std::vector<int> actions;
        if (page > 0) {
            form.button(tr(context, "Previous page"));
            actions.push_back(page - 1);
        }
        if (page + 1 < pages) {
            form.button(tr(context, "Next page"));
            actions.push_back(page + 1);
        }
        form.button(tr(context, "Schematic settings"));
        actions.push_back(-1);
        context.showMenu(form, [this, &context, actions](size_t button) {
            if (button >= actions.size()) {
                return;
            }
            if (actions[button] >= 0) {
                sendMaterials(context, actions[button]);
                return;
            }
            showSettings(context);
        });
    }

    void showSettings(ModuleContext &context) {
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return;
        }
        const auto *loaded = model(context);
        const int maximum = maximumLayer(context);
        SchematicVec anchored{};
        const auto placement = previewing_ ? preview_ : placement_;
        if (loaded != nullptr && (placed_ || previewing_)) {
            anchored = placement.anchorTarget(loaded->size);
        } else {
            const auto &position = context.world().player().position;
            anchored = {static_cast<int32_t>(position.x), static_cast<int32_t>(position.y - kEyeHeight),
                        static_cast<int32_t>(position.z)};
        }
        CustomForm form(kFormTitle);
        form.label(chat::gray() + tr(context, info().description));
        form.toggle(tr(context, "Enabled"), host->isEnabled(*this));
        form.slider(tr(context, "Render Radius"), kMinimumRadius, kMaximumRadius, kRadiusStep, radius_.value());
        form.dropdown(tr(context, "Layers"), translated(context, kLayerModeNames), layerModeIndex(layerMode_.value()));
        form.slider(tr(context, "Selected layer"), 1.0, static_cast<double>(maximum), 1.0,
                    static_cast<double>(clampLayer(layer_.value(), maximum)));
        form.input(tr(context, "Anchor X"), tr(context, "Anchor X"), std::to_string(anchored[0]));
        form.input(tr(context, "Anchor Y"), tr(context, "Anchor Y"), std::to_string(anchored[1]));
        form.input(tr(context, "Anchor Z"), tr(context, "Anchor Z"), std::to_string(anchored[2]));
        form.dropdown(tr(context, "Rotation"), schematicRotationNames(), static_cast<size_t>(placement.rotation) & 3);
        form.dropdown(tr(context, "Anchor"), translated(context, schematicAnchorNames()),
                      static_cast<size_t>(placement.anchor));
        form.toggle(tr(context, "Aim & place after closing"), false);
        context.showForm(form, [this, &context, maximum](const json::Value *values) {
            if (values == nullptr || !values->isArray() || values->mArray.size() != 11) {
                return;
            }
            submitSettings(context, *values, maximum);
        });
    }

    void submitSettings(ModuleContext &context, const json::Value &values, int maximum) {
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return;
        }
        const auto &items = values.mArray;
        SchematicVec anchored{};
        for (size_t axis = 0; axis < 3; ++axis) {
            const auto text = items[5 + axis]->string();
            try {
                size_t used = 0;
                const long long number = std::stoll(text, &used);
                if (used != text.size()) {
                    throw std::invalid_argument("trailing characters");
                }
                anchored[axis] = static_cast<int32_t>(number);
            } catch (const std::exception &) {
                context.message(chat::red() + tr(context, "Schematic anchor coordinates must be whole numbers."));
                return;
            }
        }
        const double rotation = items[8]->number(-1.0);
        const double anchor = items[9]->number(-1.0);
        if (rotation < 0.0 || rotation >= static_cast<double>(schematicRotationNames().size()) || anchor < 0.0 ||
            anchor >= static_cast<double>(schematicAnchorNames().size())) {
            context.message(chat::red() + tr(context, "Schematic placement selection was out of range."));
            return;
        }
        const bool aim = items[10]->boolean();
        const bool enabled = items[1]->boolean();
        const double radius = std::min(std::max(items[2]->number(radius_.value()), kMinimumRadius), kMaximumRadius);
        const auto mode = static_cast<size_t>(items[3]->number(0.0));
        setSetting(context, radius_, std::to_string(radius));
        if (mode < kLayerModes.size()) {
            setSetting(context, layerMode_, kLayerModes[mode]);
        }
        setSetting(context, layer_, std::to_string(clampLayer(static_cast<int>(items[4]->number(1.0)), maximum)));
        if (host->isEnabled(*this) != enabled) {
            host->setEnabled(*this, enabled);
        }
        if (const auto *loaded = model(context)) {
            setPlacement(context, SchematicPlacement::create(static_cast<SchematicRotation>(rotation),
                                                             static_cast<SchematicAnchor>(anchor), anchored,
                                                             loaded->size));
        }
        if (aim && host->isEnabled(*this)) {
            startPlacement(context, static_cast<SchematicAnchor>(anchor));
        }
    }

    DecimalSetting &radius_;
    ChoiceSetting &layerMode_;
    IntegerSetting &layer_;
    const SchematicModel *model_ = nullptr;
    std::string scope_;
    bool placed_ = false;
    SchematicPlacement placement_;
    int32_t dimension_ = 0;
    bool previewing_ = false;
    SchematicPlacement preview_;
    int32_t previewDimension_ = 0;
    bool sneaking_ = false;
    std::string status_;
    int64_t statusTick_ = 0;
    std::map<int32_t, SectionEntity> sections_;
};

SOLAR_MODULE(Schematic);

}
}
