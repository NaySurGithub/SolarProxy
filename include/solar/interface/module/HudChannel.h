#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

class SetTitlePacket;

namespace solar {

enum class HudSection {
    Keystrokes,
    Target,
    ArrayList,
    Overlay,
    Coordinates,
    Armor,
    Effects,
    Counters,
    PaperDoll,
    Minimap,
    Inventory,
    Notifications,
    Indicators,
    CustomHotbar
};

struct HudUpdate {
    std::string subtitle;
    bool showTitle = false;
    bool clearTitle = false;
};

class HudChannel {
public:
    static constexpr size_t kArrayListSize = 584;
    static constexpr size_t kTargetSize = 68;
    static constexpr size_t kKeystrokesSize = 24;
    static constexpr size_t kOverlaySize = 8;
    static constexpr size_t kCoordinatesSize = 80;
    static constexpr size_t kArmorSize = 156;
    static constexpr size_t kEffectsSize = 316;
    static constexpr size_t kCountersSize = 72;
    static constexpr size_t kPaperDollSize = 8;
    static constexpr int kMinimapSide = 16;
    static constexpr size_t kMinimapSize = 264;
    static constexpr size_t kInventorySize = 168;
    static constexpr size_t kNotificationSlots = 3;
    static constexpr size_t kNotificationTitle = 24;
    static constexpr size_t kNotificationText = 96;
    static constexpr size_t kNotificationBar = 10;
    static constexpr size_t kNotificationsSize = 400;
    static constexpr size_t kIndicatorSlots = 2;
    static constexpr size_t kIndicatorSlotSize = 9;
    static constexpr size_t kIndicatorsSize = 2 + kIndicatorSlots * kIndicatorSlotSize;
    static constexpr size_t kCustomHotbarSize = 64;
    static constexpr size_t kSectionCount = 14;
    static constexpr size_t kSize = kArrayListSize + kTargetSize + kKeystrokesSize + kOverlaySize + kCoordinatesSize +
                                    kArmorSize + kEffectsSize + kCountersSize + kPaperDollSize + kMinimapSize +
                                    kInventorySize + kNotificationsSize + kIndicatorsSize + kCustomHotbarSize;
    static constexpr char kHidden = 'x';
    static constexpr int kGridColumns = 11;
    static constexpr int kGridRows = 9;
    static std::string cell(int column, int row);
    static constexpr int32_t kTitleStayTicks = 1000000;
    static const std::string &title();

    HudChannel();

    void set(HudSection section, const std::string &text);
    void hide(HudSection section);

    static std::string text(const std::string &value, size_t width, char padding = '~');

    bool onServerTitle(SetTitlePacket &packet);
    std::optional<HudUpdate> tick();
    void setGhost(bool ghost) { ghost_ = ghost; }

private:
    bool active() const;
    std::string subtitle() const;

    std::array<std::string, kSectionCount> sections_;
    std::string native_;
    std::string lastSent_;
    bool sentField_ = false;
    int sinceSent_ = 0;
    int32_t titleTicks_;
    int titleLeft_ = 0;
    bool ghost_ = false;
};

}
