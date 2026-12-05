#include "solar/interface/module/HudChannel.h"

#include "solar/core/ChatStyle.h"

#include "Protocol/Packets/SetTitlePacket.h"

#include <algorithm>

namespace solar {
namespace {

constexpr int kResendTicks = 40;
constexpr int32_t kDefaultTitleTicks = 10 + 70 + 20;
const std::string kColorCode = chat::code('0').substr(0, chat::code('0').size() - 1);
const std::string kMarker = chat::code('0') + chat::code('5') + chat::code('0') + chat::code('r');

constexpr std::array<size_t, HudChannel::kSectionCount> kSizes = {
    HudChannel::kKeystrokesSize,  HudChannel::kTargetSize, HudChannel::kArrayListSize, HudChannel::kOverlaySize,
    HudChannel::kCoordinatesSize, HudChannel::kArmorSize,  HudChannel::kEffectsSize, HudChannel::kCountersSize,
    HudChannel::kPaperDollSize,   HudChannel::kMinimapSize, HudChannel::kInventorySize,
    HudChannel::kNotificationsSize, HudChannel::kIndicatorsSize, HudChannel::kCustomHotbarSize};
const std::array<std::string, HudChannel::kSectionCount> kTags = {"@k", "@t", "@a", "@o", "@c",
                                                                  "@r", "@e", "@n", "@d", "@m", "@i", "@x", "@j", "@b"};

size_t index(HudSection section) {
    return static_cast<size_t>(section);
}

std::string hidden(size_t section) {
    auto value = kTags[section];
    value.resize(kSizes[section], HudChannel::kHidden);
    return value;
}

}

HudChannel::HudChannel() : titleTicks_(kDefaultTitleTicks) {
    for (size_t section = 0; section < sections_.size(); ++section) {
        sections_[section] = hidden(section);
    }
}

void HudChannel::set(HudSection section, const std::string &text) {
    auto value = text;
    value.resize(kSizes[index(section)], kHidden);
    sections_[index(section)] = std::move(value);
}

void HudChannel::hide(HudSection section) {
    sections_[index(section)] = hidden(index(section));
}

std::string HudChannel::cell(int column, int row) {
    column = std::clamp(column, 0, kGridColumns - 1);
    row = std::clamp(row, 0, kGridRows - 1);
    return {static_cast<char>('a' + column), static_cast<char>('A' + row)};
}

std::string HudChannel::text(const std::string &value, size_t width, char padding) {
    std::string result;
    for (size_t position = 0; position < value.size() && result.size() < width; ++position) {
        if (value.compare(position, kColorCode.size(), kColorCode) == 0) {
            position += kColorCode.size();
            continue;
        }
        const char character = value[position];
        const auto byte = static_cast<unsigned char>(character);
        if (byte >= 0x80) {
            const size_t length = byte >= 0xF8 ? 0 : byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC2 ? 2 : 0;
            bool letter = length != 0 && position + length <= value.size();
            for (size_t next = 1; letter && next < length; ++next) {
                letter = (static_cast<unsigned char>(value[position + next]) & 0xC0) == 0x80;
            }
            if (!letter) {
                continue;
            }
            if (result.size() + length > width) {
                break;
            }
            result.append(value, position, length);
            position += length - 1;
            continue;
        }
        const bool printable = character >= 0x20 && character < 0x7f && character != padding;
        result += printable ? character : '?';
    }
    result.resize(width, padding);
    return result;
}

bool HudChannel::active() const {
    if (ghost_) {
        return false;
    }
    for (size_t section = 0; section < sections_.size(); ++section) {
        if (sections_[section] != hidden(section)) {
            return true;
        }
    }
    return false;
}

std::string HudChannel::subtitle() const {
    if (!active()) {
        return native_;
    }
    std::string result;
    result.reserve(kSize + kMarker.size() + native_.size());
    for (const auto &section : sections_) {
        result += section;
    }
    return result + kMarker + native_;
}

bool HudChannel::onServerTitle(SetTitlePacket &packet) {
    switch (packet.mType) {
    case SetTitlePacket::Type::Subtitle:
        native_ = packet.mText;
        if (!active()) {
            return false;
        }
        packet.mText = subtitle();
        lastSent_ = packet.mText;
        sentField_ = true;
        sinceSent_ = 0;
        return true;
    case SetTitlePacket::Type::Times:
        titleTicks_ = std::max(0, packet.mFadeInTime) + std::max(0, packet.mStayTime) + std::max(0, packet.mFadeOutTime);
        return false;
    case SetTitlePacket::Type::Title:
    case SetTitlePacket::Type::TitleJson:
        titleLeft_ = std::max(1, titleTicks_);
        return false;
    case SetTitlePacket::Type::Reset:
        titleTicks_ = kDefaultTitleTicks;
        [[fallthrough]];
    case SetTitlePacket::Type::Clear:
        native_.clear();
        titleLeft_ = 0;
        sinceSent_ = kResendTicks;
        lastSent_.clear();
        return false;
    default:
        return false;
    }
}

const std::string &HudChannel::title() {
    static const std::string value = chat::code('0') + chat::code('5') + chat::code('1') + chat::code('r');
    return value;
}

std::optional<HudUpdate> HudChannel::tick() {
    ++sinceSent_;
    if (titleLeft_ > 0 && --titleLeft_ == 0) {
        native_.clear();
        sinceSent_ = kResendTicks;
        lastSent_.clear();
    }
    const bool serverTitle = titleLeft_ > 0;
    if (!active()) {
        if (!sentField_) {
            return std::nullopt;
        }
        sentField_ = false;
        sinceSent_ = 0;
        std::string hiddenField;
        for (size_t section = 0; section < sections_.size(); ++section) {
            hiddenField += hidden(section);
        }
        lastSent_ = hiddenField + kMarker + native_;
        return HudUpdate{lastSent_, false, !serverTitle};
    }
    auto text = subtitle();
    if (text == lastSent_ && sinceSent_ < kResendTicks) {
        return std::nullopt;
    }
    lastSent_ = text;
    sentField_ = true;
    sinceSent_ = 0;
    return HudUpdate{std::move(text), !serverTitle, false};
}

}
