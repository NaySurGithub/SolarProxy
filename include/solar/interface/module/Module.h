#pragma once

#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/Setting.h"
#include "solar/game/render/ShapeCanvas.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace solar {

enum class ModuleCategory {
    Combat,
    Movement,
    Player,
    Visual,
    World,
    Misc
};

std::string_view toString(ModuleCategory category);

struct ModuleInfo {
    std::string id;
    std::string name;
    ModuleCategory category = ModuleCategory::Misc;
    std::string description;
    bool enabledByDefault = false;
    std::vector<std::string> aliases{};
};

class Module {
public:
    struct Subscription {
        PacketDirection direction;
        MinecraftPacketIds id;
        std::function<void(PacketEvent &)> handler;
        bool late = false;
    };

    struct FormAction {
        std::string key;
        std::string label;
    };

    explicit Module(ModuleInfo info);
    virtual ~Module() = default;

    Module(const Module &) = delete;
    Module &operator=(const Module &) = delete;

    const ModuleInfo &info() const;
    const std::vector<std::unique_ptr<SettingBase>> &settings() const;
    SettingBase *findSetting(const std::string &key) const;
    const std::vector<Subscription> &subscriptions() const;
    const std::string &formIntro() const;
    bool formShortcuts() const;
    const std::vector<std::string> &usages() const;
    const std::vector<FormAction> &formActions() const;
    virtual std::string arrayInfo() const;

    virtual void onEnable(ModuleContext &context);
    virtual void onDisable(ModuleContext &context);
    virtual void onTick(ModuleContext &context);
    virtual void onClickTick(ModuleContext &context);
    virtual void onSettingsChanged(ModuleContext &context);
    virtual void onDraw(ModuleContext &context, ShapeCanvas &canvas);
    virtual bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments);
    virtual bool onForm(ModuleContext &context);
    virtual void onAction(ModuleContext &context, const std::string &key);

protected:
    void setForm(std::string intro, bool shortcuts);
    void setUsages(std::vector<std::string> usages);
    void addFormAction(std::string key, std::string label);
    void setArrayInfo(std::vector<std::string> keys, std::string separator = " ", std::string suffix = "");
    ToggleSetting &toggle(std::string key, std::string label, bool defaultValue);
    IntegerSetting &integer(std::string key, std::string label, int defaultValue, int minimum, int maximum);
    DecimalSetting &decimal(std::string key, std::string label, double defaultValue, double minimum, double maximum,
                            double step);
    TextSetting &text(std::string key, std::string label, std::string defaultValue, size_t maximumLength);
    ChoiceSetting &choice(std::string key, std::string label, std::vector<std::string> choices,
                          std::string defaultValue);

    template <class PacketType, class Handler> void onClientPacket(Handler handler) {
        subscribe<PacketType>(PacketDirection::ClientToServer, std::move(handler));
    }

    template <class PacketType, class Handler> void onServerPacket(Handler handler) {
        subscribe<PacketType>(PacketDirection::ServerToClient, std::move(handler));
    }

    template <class PacketType, class Handler> void onLateClientPacket(Handler handler) {
        subscribe<PacketType>(PacketDirection::ClientToServer, std::move(handler), true);
    }

private:
    template <class PacketType, class Handler>
    void subscribe(PacketDirection direction, Handler handler, bool late = false) {
        static_assert(std::is_base_of_v<Packet, PacketType>, "Subscriptions must name a protocol packet type");
        subscriptions_.push_back({direction, PacketType::ID,
                                  [handler = std::move(handler)](PacketEvent &event) {
                                      handler(static_cast<PacketType &>(event.packet()), event);
                                  },
                                  late});
    }

    template <class SettingType> SettingType &add(std::unique_ptr<SettingType> setting);

    ModuleInfo info_;
    std::vector<std::unique_ptr<SettingBase>> settings_;
    std::vector<Subscription> subscriptions_;
    std::string formIntro_;
    bool formShortcuts_ = true;
    std::vector<std::string> usages_;
    std::vector<FormAction> formActions_;
    std::vector<std::string> infoKeys_;
    std::string infoSeparator_;
    std::string infoSuffix_;
};

}
