#pragma once

#include "solar/core/Logger.h"
#include "solar/network/login/LoginSkin.h"
#include "solar/mobile/engine/AccountRegistry.h"
#include "solar/mobile/engine/AppSettings.h"
#include "solar/mobile/engine/CredentialStore.h"
#include "solar/mobile/engine/EventQueue.h"
#include "solar/mobile/engine/ModuleStore.h"
#include "solar/interface/module/FriendList.h"
#include "solar/interface/module/SchematicPlacements.h"
#include "solar/interface/module/WaypointStore.h"
#include "solar/game/schematic/Schematic.h"
#include "solar/network/proxy/ProxyRunner.h"
#include "solar/services/website/SessionLog.h"
#include "solar/services/website/WebsiteClient.h"

#include "Network/Auth/MinecraftAuthentication.h"
#include "Network/Session/MultiplayerSessionDirectory.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace solar::mobile {

class MobileEngine {
public:
    MobileEngine(std::filesystem::path dataDirectory, std::shared_ptr<CredentialStore> credentialStore);
    ~MobileEngine();

    MobileEngine(const MobileEngine &) = delete;
    MobileEngine &operator=(const MobileEngine &) = delete;

    void setCredentialStore(std::shared_ptr<CredentialStore> store);

    void prepareAuthentication();
    void authenticate(bool prepared = false, const std::string &refreshToken = {});
    void importAccount(const std::string &refreshToken);
    std::string refreshAvatar();
    void cancelAuthentication();
    std::string nextEvent();
    std::string authEnvironmentStatus() const;

    std::string accounts();
    void selectAccount(const std::string &id);
    void deleteAccount(const std::string &id);
    void logout();

    std::string pingServers(const std::string &payload);
    std::string friends();
    std::string realms();
    std::string localAddress();

    void startServer(const std::string &address);
    void startRealm(const std::string &address);
    void startFriend(const std::string &address);
    void stop();
    void close();

    std::string proxyStatus();

    void runChatLine(const std::string &line);

    std::string deviceProfiles() const;
    std::string deviceProfile();
    void setDeviceProfile(const std::string &name);

    std::string customServers();
    std::string recentServers();
    void addCustomServer(const std::string &address);
    void removeCustomServer(const std::string &address);
    void recordRecentServer(const std::string &address);
    void clearRecentServers();

    void setSkin(const std::string &rgba, const std::string &armSize);
    bool hasCustomSkin();
    std::string skinArmSize();

    std::string modules();
    bool modulesAvailable() const;
    void setModuleEnabled(const std::string &id, bool enabled);
    std::string moduleSettings(const std::string &id);
    void setModuleSetting(const std::string &id, const std::string &key, const std::string &encoded);
    void setLanguage(const std::string &code);

    void setResourcePackPaths(const std::string &payload);
    std::string resourcePackPaths();
    void setSchematic(const std::string &path, bool legacyGrass);
    void clearSchematic();
    std::string schematicInfo() const;
    std::string validateResourcePack(const std::string &path) const;

private:
    enum class TargetKind {
        Server,
        Realm,
        Friend
    };

    void start(TargetKind kind, const std::string &address);
    std::shared_ptr<CredentialStore> credentialStore();
    std::optional<std::string> loadCredential(const std::string &key);
    static bool isCredentialKey(const std::string &key);
    void migrateLegacyCredentials();
    std::shared_ptr<MinecraftAuthentication> authentication();
    bool hasCachedToken();
    void resetAuthentication(bool forgetToken);
    std::string storeAvatar(const XboxLiveToken &token);
    XboxLiveToken resolveIdentity(MinecraftAuthentication &authentication);
    void requireStoppedProxy();
    void saveCurrentAccountToken();
    std::vector<std::shared_ptr<const ResourcePack>> loadResourcePacks(std::string *visualsUuid = nullptr);
    void rebuildCustomSkin(const SettingsData &settings);
    void transformClientData(ClientData &data);
    void stopProxy();

    const std::filesystem::path dataDirectory_;
    const Logger logger_;
    const WebsiteClient website_;
    SessionLog sessionLog_;
    EventQueue events_;
    AppSettings settings_;
    std::shared_ptr<ModuleConfig> moduleConfig_;
    std::shared_ptr<FriendList> friends_;
    std::shared_ptr<WaypointStore> waypoints_;
    std::shared_ptr<SchematicPlacements> schematicPlacements_;
    mutable std::mutex schematicMutex_;
    std::shared_ptr<const LoadedSchematic> schematic_;
    ModuleStore modules_;

    std::mutex credentialMutex_;
    std::shared_ptr<CredentialStore> customCredentialStore_;
    std::shared_ptr<FileCredentialStore> fileCredentialStore_;
    AccountRegistry accountRegistry_;

    std::mutex authOperationMutex_;
    std::atomic<bool> authenticating_{false};
    std::mutex authMutex_;
    std::shared_ptr<MinecraftAuthentication> authentication_;
    std::atomic<bool> authCancel_{false};
    std::mutex identityMutex_;
    std::string xuid_;

    std::mutex skinMutex_;
    std::optional<CustomSkin> customSkin_;

    std::mutex proxyMutex_;
    std::unique_ptr<MultiplayerSessionDirectory> friendSession_;
    std::unique_ptr<ProxyRunner> proxy_;
    std::string targetAddress_;
};

}
