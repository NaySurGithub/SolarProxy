#pragma once

#include "solar/core/Logger.h"
#include "solar/interface/module/Module.h"
#include "solar/interface/module/ModuleConfig.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <set>
#include <utility>
#include <vector>

namespace solar {

class ModuleHost {
public:
    ModuleHost(ModuleContext &context, std::shared_ptr<ModuleConfig> config, const Logger &logger,
               bool premiumEnforced = false, const std::vector<std::string> &lockedModules = {});
    ~ModuleHost();

    ModuleHost(const ModuleHost &) = delete;
    ModuleHost &operator=(const ModuleHost &) = delete;

    bool wants(PacketDirection direction, MinecraftPacketIds id) const;
    void dispatch(PacketEvent &event);
    bool wantsLate(PacketDirection direction, MinecraftPacketIds id) const;
    void dispatchLate(PacketEvent &event);
    void tick();
    void refreshSettingOptions();
    void clickTick();
    void draw(ShapeCanvas &canvas);
    void shutdown();

    ModuleConfig &config();
    Module *find(const std::string &idOrName);
    bool isEnabled(const Module &module) const;
    bool setEnabled(Module &module, bool enabled);
    bool requiresPremium(const Module &module) const;
    void setPremiumLocks(bool enforced, const std::vector<std::string> &lockedModules);
    void setSetting(Module &module, SettingBase &setting, const std::string &text);
    bool setSettingValue(Module &module, SettingBase &setting, const json::Value &value);
    std::vector<Module *> modules();

private:
    struct Instance {
        std::unique_ptr<Module> module;
        bool enabled = false;
    };

    void synchronize();
    void applySettings(Instance &instance);
    void changeState(Instance &instance, bool enabled);
    void rebuildIndex();

    ModuleContext &context_;
    std::shared_ptr<ModuleConfig> config_;
    const Logger &logger_;
    std::vector<Instance> instances_;
    std::map<std::pair<PacketDirection, MinecraftPacketIds>, std::vector<const Module::Subscription *>> index_;
    std::map<std::pair<PacketDirection, MinecraftPacketIds>, std::vector<const Module::Subscription *>> lateIndex_;
    uint64_t revision_ = UINT64_MAX;
    bool premiumEnforced_ = false;
    std::set<std::string> premiumLockedModules_;
};

}
