#include "solar/core/ChatStyle.h"
#include "solar/game/world/BlockActions.h"
#include "solar/game/world/BlockWorld.h"
#include "solar/game/world/Inventory.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/BlockDefinition.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace solar {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kChestRadius = 5;
constexpr std::chrono::seconds kContainerTimeout{5};
constexpr std::chrono::seconds kTransferTimeout{3};
constexpr std::chrono::milliseconds kChestSettleDelay{350};
constexpr std::chrono::milliseconds kTransferDelay{750};
constexpr std::chrono::milliseconds kCommandDelay{300};
constexpr std::chrono::milliseconds kMenuSettleDelay{400};
constexpr std::chrono::milliseconds kConfirmDelay{300};
constexpr std::chrono::milliseconds kCloseDelay{350};
constexpr std::chrono::milliseconds kReopenDelay{100};
constexpr std::chrono::seconds kAimTimeout{1};
constexpr std::chrono::milliseconds kAimDelay{75};
constexpr std::chrono::milliseconds kConfirmTimeout{300};
constexpr int kMaxFruitlessSales = 3;
constexpr int kOpenContainerSlots = 256;
constexpr int kGreenPaneData = 13;
const std::string kNamespace = "minecraft:";

enum class Phase {
    Idle,
    Start,
    PickChest,
    ReopenWait,
    AwaitInput,
    AimDelay,
    AwaitChest,
    ChestSettle,
    Drain,
    DrainTransfer,
    DrainDelay,
    SellBegin,
    SellCommandDelay,
    AwaitMenu,
    MenuSettle,
    Fill,
    FillTransfer,
    FillDelay,
    ConfirmDelay,
    AwaitConfirm,
    CloseDelay,
    AfterCloseDelay
};

bool chestBlock(const std::string &name) {
    if (name == "minecraft:chest" || name == "minecraft:trapped_chest") {
        return true;
    }
    const std::string suffix = "_copper_chest";
    return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool stealable(ContainerType type) {
    switch (type) {
    case ContainerType::Container:
    case ContainerType::Dispenser:
    case ContainerType::Dropper:
    case ContainerType::Hopper:
    case ContainerType::MinecartChest:
    case ContainerType::MinecartHopper:
    case ContainerType::ChestBoat:
    case ContainerType::DecoratedPot:
    case ContainerType::Crafter:
        return true;
    default:
        return false;
    }
}

bool endsWith(const std::string &text, const std::string &suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool greenPane(const ItemStack &item) {
    const auto name = itemIdentifier(item);
    if (name == "minecraft:green_stained_glass_pane" || endsWith(name, ":green_stained_glass_pane")) {
        return true;
    }
    return (name == "minecraft:stained_glass_pane" || endsWith(name, ":stained_glass_pane")) &&
           item.mDamage == kGreenPaneData;
}

bool present(const ItemStack &item) {
    return !item.isAir() && item.mCount > 0;
}

std::string resolveName(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    if (!name.empty() && name.find(':') == std::string::npos) {
        name = kNamespace + name;
    }
    return name;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

class AutoSell final : public Module {
public:
    AutoSell()
        : Module({"auto_sell", "AutoSell", ModuleCategory::Player,
                  "Collects the configured item from nearby chests and sells it automatically through the server's "
                  "/sell menu."}),
          item_(text("item", "Item", "", 128)) {
        setUsages({"<item...>"});
        onClientPacket<PlayerAuthInputPacket>([this](PlayerAuthInputPacket &packet, PacketEvent &) {
            applyInteraction(packet);
        });
    }

    void onEnable(ModuleContext &) override {
        reset();
        phase_ = Phase::Start;
    }

    void onDisable(ModuleContext &context) override {
        closeContainer(context);
        reset();
    }

    void onClickTick(ModuleContext &context) override {
        step(context);
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        std::string joined;
        for (const auto &argument : arguments) {
            joined += (joined.empty() ? "" : " ") + argument;
        }
        const auto name = resolveName(trimmed(joined));
        if (!knownItem(context, name)) {
            context.message(chat::red() + trf(context, "{0} cannot find {1} in this server's item registry.", {"AutoSell", name}));
            return true;
        }
        if (auto *host = context.moduleHost()) {
            host->setSetting(*this, item_, name);
        }
        context.message(chat::code('6') + "AutoSell" + chat::gray() + " " +
                        trf(context, "item set to {0}.", {chat::code('6') + name + chat::gray()}));
        return true;
    }

private:
    struct Interaction {
        InventoryTransactionPacket packet;
        Clock::time_point queuedAt;
        bool ready = false;
    };

    void reset() {
        phase_ = Phase::Idle;
        interaction_.reset();
        drained_.clear();
        request_.reset();
        finalSale_ = false;
        fruitless_ = 0;
    }

    std::string itemName() const {
        const auto name = trimmed(item_.value());
        return name == "none" || name == "None" ? std::string() : name;
    }

    static bool knownItem(ModuleContext &context, const std::string &name) {
        const auto names = context.itemNames();
        return !name.empty() && std::find(names.begin(), names.end(), name) != names.end();
    }

    void stop(ModuleContext &context, const std::string &message) {
        context.message(message);
        closeContainer(context);
        reset();
        if (auto *host = context.moduleHost()) {
            host->setEnabled(*this, false);
        }
    }

    void finish(ModuleContext &context, const std::string &reason) {
        stop(context, chat::code('6') + "AutoSell" + chat::gray() + " " + trf(context, "stopped: {0}.", {reason}));
    }

    void fail(ModuleContext &context, const std::string &reason) {
        stop(context, chat::red() + trf(context, "{0} stopped: {1}.", {"AutoSell", reason}));
    }

    void wait(Clock::duration duration, Phase next) {
        waitUntil_ = Clock::now() + duration;
        phase_ = next;
    }

    bool waiting() const {
        return Clock::now() < waitUntil_;
    }

    static bool closeContainer(ModuleContext &context) {
        const auto closed = context.inventory().closeOpenContainer();
        if (!closed) {
            return false;
        }
        ContainerClosePacket packet;
        packet.mWindowId = static_cast<int8_t>(closed->windowId);
        packet.mType = closed->type;
        packet.mServerInitiated = true;
        context.sendToPlayer(packet);
        return true;
    }

    static std::vector<BlockPos> nearbyChests(ModuleContext &context) {
        const auto position = context.world().player().position;
        const int originX = static_cast<int>(std::floor(position.x));
        const int originY = static_cast<int>(std::floor(position.y));
        const int originZ = static_cast<int>(std::floor(position.z));
        std::vector<BlockPos> chests;
        for (int x = -kChestRadius; x <= kChestRadius; ++x) {
            for (int y = -kChestRadius; y <= kChestRadius; ++y) {
                for (int z = -kChestRadius; z <= kChestRadius; ++z) {
                    if (x * x + y * y + z * z > kChestRadius * kChestRadius) {
                        continue;
                    }
                    const BlockPos block{originX + x, originY + y, originZ + z};
                    const auto lookup = context.blocks().blockAt(block.x, block.y, block.z);
                    if (lookup.found() && chestBlock(lookup.state->name)) {
                        chests.push_back(block);
                    }
                }
            }
        }
        const auto distance = [&position](const BlockPos &block) {
            const double dx = position.x - (block.x + 0.5);
            const double dy = position.y - (block.y + 0.5);
            const double dz = position.z - (block.z + 0.5);
            return dx * dx + dy * dy + dz * dz;
        };
        std::stable_sort(chests.begin(), chests.end(), [&distance](const BlockPos &left, const BlockPos &right) {
            return distance(left) < distance(right);
        });
        return chests;
    }

    std::optional<BlockPos> nextChest(ModuleContext &context) const {
        for (const auto &chest : nearbyChests(context)) {
            if (drained_.count(std::make_tuple(chest.x, chest.y, chest.z)) == 0) {
                return chest;
            }
        }
        return std::nullopt;
    }

    void markDrained(const BlockPos &chest) {
        drained_.insert(std::make_tuple(chest.x, chest.y, chest.z));
    }

    static std::pair<int, Vector3f> clickGeometry(const BlockPos &position, const Vector3f &player) {
        const double ox = player.x - (position.x + 0.5);
        const double oy = player.y - (position.y + 0.5);
        const double oz = player.z - (position.z + 0.5);
        const double ax = std::abs(ox);
        const double ay = std::abs(oy);
        const double az = std::abs(oz);
        Vector3f clicked{0.5f, 0.5f, 0.5f};
        if (ay >= ax && ay >= az) {
            clicked.y = oy >= 0 ? 1.0f : 0.0f;
            return {oy >= 0 ? 1 : 0, clicked};
        }
        if (ax >= az) {
            clicked.x = ox >= 0 ? 1.0f : 0.0f;
            return {ox >= 0 ? 5 : 4, clicked};
        }
        clicked.z = oz >= 0 ? 1.0f : 0.0f;
        return {oz >= 0 ? 3 : 2, clicked};
    }

    bool queueChestOpen(ModuleContext &context, const BlockPos &chest) {
        const auto lookup = context.blocks().blockAt(chest.x, chest.y, chest.z);
        if (!lookup.found()) {
            return false;
        }
        const auto &inventory = context.inventory();
        const auto [face, clicked] = clickGeometry(chest, context.world().player().position);
        Interaction interaction;
        auto &packet = interaction.packet;
        packet.mTransactionType = InventoryTransactionType::ItemUse;
        packet.mActionType = static_cast<int32_t>(BlockUseKind::ClickBlock);
        packet.mTriggerType = ItemUseTriggerType::PlayerInput;
        packet.mBlockPosition = {chest.x, chest.y, chest.z};
        packet.mBlockFace = face;
        packet.mHotbarSlot = inventory.selectedSlot();
        packet.mItemInHand = inventory.heldItem();
        packet.mClickPosition = clicked;
        packet.mBlockDefinition = std::make_shared<BlockDefinition>(lookup.state->name,
                                                                    static_cast<int>(lookup.networkId),
                                                                    lookup.state->states);
        packet.mClientInteractPrediction = ItemUsePredictedResult::Success;
        interaction.queuedAt = Clock::now();
        interaction_ = std::move(interaction);
        return true;
    }

    void applyInteraction(const PlayerAuthInputPacket &input) {
        if (!interaction_ || interaction_->ready) {
            return;
        }
        if (Clock::now() - interaction_->queuedAt > kContainerTimeout) {
            interaction_.reset();
            return;
        }
        if (input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformItemInteraction)) ||
            input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformItemStackRequest)) ||
            input.hasInputFlag(static_cast<int32_t>(PlayerAuthInputData::PerformBlockActions))) {
            return;
        }
        interaction_->packet.mPlayerPosition = input.mPosition;
        interaction_->ready = true;
    }

    static bool chestReady(ModuleContext &context) {
        const auto &open = context.inventory().openContainer();
        return open && stealable(open->type) && !open->slots.empty();
    }

    static bool menuReady(ModuleContext &context) {
        const auto &open = context.inventory().openContainer();
        return open && !open->slots.empty();
    }

    std::optional<int> containerItem(ModuleContext &context) const {
        const auto &open = context.inventory().openContainer();
        if (!open) {
            return std::nullopt;
        }
        const auto name = itemName();
        for (const auto &[slot, stack] : open->slots) {
            if (slot >= 0 && slot < kOpenContainerSlots && present(stack) && itemIdentifier(stack) == name) {
                return slot;
            }
        }
        return std::nullopt;
    }

    static std::optional<int> emptyInventorySlot(ModuleContext &context) {
        auto &inventory = context.inventory();
        for (const auto &[first, last] : std::array<std::pair<int, int>, 2>{{{9, 36}, {0, 9}}}) {
            for (int slot = first; slot < last; ++slot) {
                if (!present(inventory.item({ContainerKind::Inventory, slot}))) {
                    return slot;
                }
            }
        }
        return std::nullopt;
    }

    std::optional<int> inventoryItem(ModuleContext &context) const {
        const auto name = itemName();
        return context.inventory().findSlot(0, Inventory::kInventorySize, [&name](const ItemStack &stack) {
            return itemIdentifier(stack) == name;
        });
    }

    static std::optional<int> emptyContainerSlot(ModuleContext &context) {
        const auto &open = context.inventory().openContainer();
        if (!open) {
            return std::nullopt;
        }
        for (const auto &[slot, stack] : open->slots) {
            if (slot >= 0 && slot < kOpenContainerSlots && !present(stack)) {
                return slot;
            }
        }
        return std::nullopt;
    }

    void beginSale(bool finalSale) {
        finalSale_ = finalSale;
        fruitless_ = 0;
        phase_ = Phase::SellBegin;
    }

    void failSale(ModuleContext &context) {
        fail(context, tr(context, finalSale_ ? "the /sell menu could not complete the final sale"
                                            : "the /sell menu could not complete the sale"));
    }

    bool awaitRequest(ModuleContext &context, bool &accepted) {
        auto &inventory = context.inventory();
        const auto status = inventory.requestStatus(*request_);
        if (status == RequestStatus::Pending) {
            if (Clock::now() < requestDeadline_) {
                return false;
            }
            inventory.forgetRequest(*request_);
            request_.reset();
            accepted = false;
            return true;
        }
        inventory.forgetRequest(*request_);
        request_.reset();
        accepted = status == RequestStatus::Accepted;
        return true;
    }

    void step(ModuleContext &context) {
        switch (phase_) {
        case Phase::Idle:
            return;
        case Phase::Start:
            start(context);
            return;
        case Phase::PickChest: {
            const auto chest = nextChest(context);
            if (!chest) {
                if (inventoryItem(context)) {
                    beginSale(true);
                } else {
                    finish(context, tr(context, "no configured items remain in nearby chests"));
                }
                return;
            }
            chest_ = *chest;
            if (closeContainer(context)) {
                wait(kReopenDelay, Phase::ReopenWait);
            } else {
                phase_ = Phase::ReopenWait;
                waitUntil_ = {};
            }
            return;
        }
        case Phase::ReopenWait:
            if (waiting()) {
                return;
            }
            if (!queueChestOpen(context, chest_)) {
                markDrained(chest_);
                phase_ = Phase::PickChest;
                return;
            }
            phase_ = Phase::AwaitInput;
            return;
        case Phase::AwaitInput:
            if (interaction_ && interaction_->ready) {
                wait(kAimDelay, Phase::AimDelay);
                return;
            }
            if (!interaction_ || Clock::now() - interaction_->queuedAt >= kAimTimeout) {
                interaction_.reset();
                markDrained(chest_);
                phase_ = Phase::PickChest;
            }
            return;
        case Phase::AimDelay:
            if (waiting()) {
                return;
            }
            context.sendToServer(interaction_->packet);
            interaction_.reset();
            containerDeadline_ = Clock::now() + kContainerTimeout;
            phase_ = Phase::AwaitChest;
            return;
        case Phase::AwaitChest:
            if (chestReady(context)) {
                wait(kChestSettleDelay, Phase::ChestSettle);
                return;
            }
            if (Clock::now() >= containerDeadline_) {
                markDrained(chest_);
                phase_ = Phase::PickChest;
            }
            return;
        case Phase::ChestSettle:
            if (!waiting()) {
                phase_ = Phase::Drain;
            }
            return;
        case Phase::Drain:
            drain(context);
            return;
        case Phase::DrainTransfer: {
            bool accepted = false;
            if (!awaitRequest(context, accepted)) {
                return;
            }
            if (!accepted) {
                closeContainer(context);
                fail(context, tr(context, "an inventory transfer was rejected"));
                return;
            }
            wait(kTransferDelay, Phase::DrainDelay);
            return;
        }
        case Phase::DrainDelay:
            if (!waiting()) {
                phase_ = Phase::Drain;
            }
            return;
        case Phase::SellBegin:
            if (!inventoryItem(context)) {
                phase_ = finalSale_ ? Phase::Idle : Phase::PickChest;
                if (finalSale_) {
                    finish(context, tr(context, "no configured items remain in nearby chests"));
                }
                return;
            }
            closeContainer(context);
            wait(kCommandDelay, Phase::SellCommandDelay);
            return;
        case Phase::SellCommandDelay: {
            if (waiting()) {
                return;
            }
            CommandRequestPacket command;
            command.mCommand = "/sell";
            command.mOrigin.mOrigin = CommandOriginType::Player;
            command.mOrigin.mUuid = randomUuid();
            command.mInternal = false;
            context.sendToServer(command);
            containerDeadline_ = Clock::now() + kContainerTimeout;
            phase_ = Phase::AwaitMenu;
            return;
        }
        case Phase::AwaitMenu:
            if (menuReady(context)) {
                wait(kMenuSettleDelay, Phase::MenuSettle);
                return;
            }
            if (Clock::now() >= containerDeadline_) {
                failSale(context);
            }
            return;
        case Phase::MenuSettle:
            if (!waiting()) {
                phase_ = Phase::Fill;
            }
            return;
        case Phase::Fill:
            fill(context);
            return;
        case Phase::FillTransfer: {
            bool accepted = false;
            if (!awaitRequest(context, accepted)) {
                return;
            }
            if (!accepted) {
                failSale(context);
                return;
            }
            wait(kTransferDelay, Phase::FillDelay);
            return;
        }
        case Phase::FillDelay:
            if (!waiting()) {
                phase_ = Phase::Fill;
            }
            return;
        case Phase::ConfirmDelay:
            if (waiting()) {
                return;
            }
            if (clickGreenPane(context)) {
                requestDeadline_ = Clock::now() + kConfirmTimeout;
                phase_ = Phase::AwaitConfirm;
            } else {
                wait(kCloseDelay, Phase::CloseDelay);
            }
            return;
        case Phase::AwaitConfirm: {
            auto &inventory = context.inventory();
            if (inventory.requestStatus(*request_) == RequestStatus::Pending && Clock::now() < requestDeadline_) {
                return;
            }
            inventory.forgetRequest(*request_);
            request_.reset();
            wait(kCloseDelay, Phase::CloseDelay);
            return;
        }
        case Phase::CloseDelay:
            if (waiting()) {
                return;
            }
            closeContainer(context);
            wait(kCloseDelay, Phase::AfterCloseDelay);
            return;
        case Phase::AfterCloseDelay:
            if (waiting()) {
                return;
            }
            if (!inventoryItem(context)) {
                fruitless_ = 0;
                phase_ = Phase::SellBegin;
                return;
            }
            if (++fruitless_ >= kMaxFruitlessSales) {
                failSale(context);
                return;
            }
            phase_ = Phase::SellBegin;
            return;
        }
    }

    void start(ModuleContext &context) {
        const auto name = itemName();
        auto *host = context.moduleHost();
        if (name.empty()) {
            stop(context, chat::red() + trf(context, "{0} requires an item. Use {1} first.", {"AutoSell", "/.autosell <item>"}));
            return;
        }
        if (!knownItem(context, name)) {
            stop(context, chat::red() + trf(context, "{0} cannot find {1} in this server's item registry.", {"AutoSell", name}));
            return;
        }
        if (host != nullptr) {
            if (auto *steal = host->find("auto_steal"); steal != nullptr && host->isEnabled(*steal)) {
                host->setEnabled(*steal, false);
                context.message(chat::code('6') + "AutoSell" + chat::gray() + ": " +
                                trf(context, "{0} was disabled to keep container actions synchronized.", {"AutoSteal"}));
            }
        }
        context.message(chat::code('6') + "AutoSell" + chat::gray() + " " +
                        trf(context, "started for {0}.", {chat::code('6') + name + chat::gray()}));
        if (nearbyChests(context).empty()) {
            finish(context, tr(context, "no chests were found within 5 blocks"));
            return;
        }
        phase_ = Phase::PickChest;
    }

    void drain(ModuleContext &context) {
        auto &inventory = context.inventory();
        const auto source = containerItem(context);
        if (!source) {
            closeContainer(context);
            markDrained(chest_);
            phase_ = Phase::PickChest;
            return;
        }
        const auto destination = emptyInventorySlot(context);
        if (!destination) {
            closeContainer(context);
            beginSale(false);
            return;
        }
        request_ = inventory.place({ContainerKind::Open, *source}, {ContainerKind::Inventory, *destination});
        if (!request_) {
            closeContainer(context);
            fail(context, tr(context, "an inventory transfer was rejected"));
            return;
        }
        requestDeadline_ = Clock::now() + kTransferTimeout;
        phase_ = Phase::DrainTransfer;
    }

    void fill(ModuleContext &context) {
        auto &inventory = context.inventory();
        const auto source = inventoryItem(context);
        const auto destination = source ? emptyContainerSlot(context) : std::nullopt;
        if (!source || !destination) {
            wait(kConfirmDelay, Phase::ConfirmDelay);
            return;
        }
        request_ = inventory.place({ContainerKind::Inventory, *source}, {ContainerKind::Open, *destination});
        if (!request_) {
            failSale(context);
            return;
        }
        requestDeadline_ = Clock::now() + kTransferTimeout;
        phase_ = Phase::FillTransfer;
    }

    bool clickGreenPane(ModuleContext &context) {
        auto &inventory = context.inventory();
        const auto &open = inventory.openContainer();
        if (!open) {
            return false;
        }
        for (const auto &[slot, stack] : open->slots) {
            if (slot < 0 || slot >= kOpenContainerSlots || !present(stack) || stack.mNetId == 0 || !greenPane(stack)) {
                continue;
            }
            request_ = inventory.takeToCursor({ContainerKind::Open, slot}, 1);
            return request_.has_value();
        }
        return false;
    }

    Uuid randomUuid() {
        uint64_t most = random_();
        uint64_t least = random_();
        most = (most & ~0xF000ULL) | 0x4000ULL;
        least = (least & ~0xC000000000000000ULL) | 0x8000000000000000ULL;
        return {most, least};
    }

    TextSetting &item_;
    Phase phase_ = Phase::Idle;
    Clock::time_point waitUntil_{};
    Clock::time_point containerDeadline_{};
    Clock::time_point requestDeadline_{};
    std::optional<Interaction> interaction_;
    std::optional<int32_t> request_;
    std::set<std::tuple<int, int, int>> drained_;
    BlockPos chest_;
    bool finalSale_ = false;
    int fruitless_ = 0;
    std::mt19937_64 random_{std::random_device{}()};
};

SOLAR_MODULE(AutoSell);

}
}
