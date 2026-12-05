#import "SolarMobile/Mobileapi.objc.h"

#import <Security/Security.h>

#include "solar/mobile/engine/Memory.h"
#include "solar/mobile/engine/MobileEngine.h"

#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

NSString *const kErrorDomain = @"SolarMobile";

std::string text(NSString *value) {
    return value == nil ? std::string() : std::string(value.UTF8String);
}

NSString *objcString(const std::string &value) {
    return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding] ?: @"";
}

NSError *makeError(const std::string &message) {
    return [NSError errorWithDomain:kErrorDomain code:1 userInfo:@{NSLocalizedDescriptionKey : objcString(message)}];
}

BOOL guarded(NSError **error, const std::function<void()> &action) {
    try {
        action();
        return YES;
    } catch (const std::exception &failure) {
        if (error != nullptr) {
            *error = makeError(failure.what());
        }
    } catch (...) {
        if (error != nullptr) {
            *error = makeError("Unknown engine error");
        }
    }
    return NO;
}

NSString *guardedString(const std::function<std::string()> &action) {
    try {
        return objcString(action());
    } catch (...) {
        return @"";
    }
}

class ObjectiveCCredentialStore final : public solar::mobile::CredentialStore {
public:
    explicit ObjectiveCCredentialStore(id<MobileapiCredentialStore> store) : store_(store) {
    }

    std::optional<std::string> load(const std::string &key) override {
        NSError *error = nil;
        NSData *data = [store_ load:objcString(key) error:&error];
        if (error != nil) {
            throw std::runtime_error(text(error.localizedDescription));
        }
        if (data == nil) {
            return std::nullopt;
        }
        return std::string(static_cast<const char *>(data.bytes), data.length);
    }

    void store(const std::string &key, const std::string &value) override {
        NSError *error = nil;
        NSData *data = [NSData dataWithBytes:value.data() length:value.size()];
        if (![store_ store:objcString(key) data:data error:&error]) {
            throw std::runtime_error(error == nil ? "Credential store failed" : text(error.localizedDescription));
        }
    }

    void remove(const std::string &key) override {
        NSError *error = nil;
        if (![store_ delete:objcString(key) error:&error]) {
            throw std::runtime_error(error == nil ? "Credential store failed" : text(error.localizedDescription));
        }
    }

private:
    id<MobileapiCredentialStore> store_;
};

class KeychainCredentialStore final : public solar::mobile::CredentialStore {
public:
    std::optional<std::string> load(const std::string &key) override {
        NSMutableDictionary *query = baseQuery(key);
        query[(__bridge id)kSecReturnData] = @YES;
        query[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
        CFTypeRef result = nullptr;
        const OSStatus status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
        if (status == errSecItemNotFound) {
            return std::nullopt;
        }
        if (status != errSecSuccess) {
            fail("load", key, status);
        }
        NSData *data = (__bridge_transfer NSData *)result;
        return std::string(static_cast<const char *>(data.bytes), data.length);
    }

    void store(const std::string &key, const std::string &value) override {
        NSData *data = [NSData dataWithBytes:value.data() length:value.size()];
        NSDictionary *attributes = @{
            (__bridge id)kSecValueData : data,
            (__bridge id)kSecAttrAccessible : (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
        };
        OSStatus status = SecItemUpdate((__bridge CFDictionaryRef)baseQuery(key), (__bridge CFDictionaryRef)attributes);
        if (status == errSecItemNotFound) {
            NSMutableDictionary *item = baseQuery(key);
            [item addEntriesFromDictionary:attributes];
            status = SecItemAdd((__bridge CFDictionaryRef)item, nullptr);
        }
        if (status != errSecSuccess) {
            fail("save", key, status);
        }
    }

    void remove(const std::string &key) override {
        const OSStatus status = SecItemDelete((__bridge CFDictionaryRef)baseQuery(key));
        if (status != errSecSuccess && status != errSecItemNotFound) {
            fail("delete", key, status);
        }
    }

private:
    static NSMutableDictionary *baseQuery(const std::string &key) {
        return [@{
            (__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
            (__bridge id)kSecAttrService : @"com.solarproxy.SolarMobile.credentials",
            (__bridge id)kSecAttrAccount : objcString(key),
            (__bridge id)kSecAttrSynchronizable : @NO,
        } mutableCopy];
    }

    [[noreturn]] static void fail(const char *operation, const std::string &key, OSStatus status) {
        throw std::runtime_error(std::string("Keychain could not ") + operation + " " + key + " (OSStatus " +
                                 std::to_string(static_cast<int>(status)) + ")");
    }
};

std::shared_ptr<solar::mobile::CredentialStore> adapt(id<MobileapiCredentialStore> store) {
    if (store == nil) {
        return std::make_shared<KeychainCredentialStore>();
    }
    return std::make_shared<ObjectiveCCredentialStore>(store);
}

}

@implementation MobileapiEngine {
    std::unique_ptr<solar::mobile::MobileEngine> _engine;
}

- (nullable instancetype)init:(NSString *)dataDirectory {
    return [self initWithCredentialStore:dataDirectory store:nil];
}

- (nullable instancetype)initWithCredentialStore:(NSString *)dataDirectory store:(id<MobileapiCredentialStore>)store {
    self = [super init];
    if (self == nil) {
        return nil;
    }
    try {
        _engine = std::make_unique<solar::mobile::MobileEngine>(text(dataDirectory), adapt(store));
    } catch (const std::exception &) {
        return nil;
    }
    return self;
}

- (NSString *)accounts {
    return guardedString([self] {
        return _engine->accounts();
    });
}

- (BOOL)addCustomServer:(NSString *)address error:(NSError **)error {
    return guarded(error, [&] {
        _engine->addCustomServer(text(address));
    });
}

- (NSString *)authEnvironmentStatus {
    return guardedString([self] {
        return _engine->authEnvironmentStatus();
    });
}

- (BOOL)authenticate:(NSError **)error {
    return guarded(error, [&] {
        _engine->authenticate();
    });
}

- (BOOL)importAccount:(NSString *)refreshToken error:(NSError **)error {
    return guarded(error, [&] {
        _engine->importAccount(text(refreshToken));
    });
}

- (void)cancelAuthentication {
    _engine->cancelAuthentication();
}

- (BOOL)clearRecentServers:(NSError **)error {
    return guarded(error, [&] {
        _engine->clearRecentServers();
    });
}

- (void)clearSchematic {
    _engine->clearSchematic();
}

- (void)close {
    _engine->close();
}

- (NSString *)customServers {
    return guardedString([self] {
        return _engine->customServers();
    });
}

- (BOOL)deleteAccount:(NSString *)id_ error:(NSError **)error {
    return guarded(error, [&] {
        _engine->deleteAccount(text(id_));
    });
}

- (NSString *)deviceProfile {
    return guardedString([self] {
        return _engine->deviceProfile();
    });
}

- (NSString *)deviceProfiles {
    return guardedString([self] {
        return _engine->deviceProfiles();
    });
}

- (NSString *)friends {
    return guardedString([self] {
        return _engine->friends();
    });
}

- (BOOL)hasCustomSkin {
    return _engine->hasCustomSkin() ? YES : NO;
}

- (NSString *)localAddress {
    return guardedString([self] {
        return _engine->localAddress();
    });
}

- (void)logout {
    _engine->logout();
}

- (NSString *)moduleSettings:(NSString *)id_ {
    return guardedString([&] {
        return _engine->moduleSettings(text(id_));
    });
}

- (NSString *)modules {
    return guardedString([self] {
        return _engine->modules();
    });
}

- (BOOL)modulesAvailable {
    return _engine->modulesAvailable() ? YES : NO;
}

- (NSString *)nextEvent {
    return guardedString([self] {
        return _engine->nextEvent();
    });
}

- (NSString *)pingServers:(NSString *)payload {
    return guardedString([&] {
        return _engine->pingServers(text(payload));
    });
}

- (NSString *)realms {
    return guardedString([self] {
        return _engine->realms();
    });
}

- (NSString *)recentServers {
    return guardedString([self] {
        return _engine->recentServers();
    });
}

- (BOOL)recordRecentServer:(NSString *)address error:(NSError **)error {
    return guarded(error, [&] {
        _engine->recordRecentServer(text(address));
    });
}

- (BOOL)removeCustomServer:(NSString *)address error:(NSError **)error {
    return guarded(error, [&] {
        _engine->removeCustomServer(text(address));
    });
}

- (NSString *)resourcePackPaths {
    return guardedString([self] {
        return _engine->resourcePackPaths();
    });
}

- (NSString *)schematicInfo {
    return guardedString([self] {
        return _engine->schematicInfo();
    });
}

- (BOOL)selectAccount:(NSString *)id_ error:(NSError **)error {
    return guarded(error, [&] {
        _engine->selectAccount(text(id_));
    });
}

- (void)setCredentialStore:(id<MobileapiCredentialStore>)store {
    try {
        _engine->setCredentialStore(adapt(store));
    } catch (...) {
    }
}

- (BOOL)setDeviceProfile:(NSString *)name error:(NSError **)error {
    return guarded(error, [&] {
        _engine->setDeviceProfile(text(name));
    });
}

- (BOOL)setModuleEnabled:(NSString *)id_ enabled:(BOOL)enabled error:(NSError **)error {
    return guarded(error, [&] {
        _engine->setModuleEnabled(text(id_), enabled == YES);
    });
}

- (BOOL)setModuleSetting:(NSString *)id_ key:(NSString *)key encoded:(NSString *)encoded error:(NSError **)error {
    return guarded(error, [&] {
        _engine->setModuleSetting(text(id_), text(key), text(encoded));
    });
}

- (void)setLanguage:(NSString *)code {
    _engine->setLanguage(text(code));
}

- (BOOL)setResourcePackPaths:(NSString *)payload error:(NSError **)error {
    return guarded(error, [&] {
        _engine->setResourcePackPaths(text(payload));
    });
}

- (BOOL)setSchematic:(NSString *)path legacyGrass:(BOOL)legacyGrass error:(NSError **)error {
    return guarded(error, [&] {
        _engine->setSchematic(text(path), legacyGrass == YES);
    });
}

- (BOOL)setSkin:(NSData *)rgba armSize:(NSString *)armSize error:(NSError **)error {
    return guarded(error, [&] {
        const std::string pixels =
            rgba == nil ? std::string() : std::string(static_cast<const char *>(rgba.bytes), rgba.length);
        _engine->setSkin(pixels, text(armSize));
    });
}

- (NSString *)skinArmSize {
    return guardedString([self] {
        return _engine->skinArmSize();
    });
}

- (BOOL)startFriend:(NSString *)address error:(NSError **)error {
    return guarded(error, [&] {
        _engine->startFriend(text(address));
    });
}

- (BOOL)startRealm:(NSString *)address error:(NSError **)error {
    return guarded(error, [&] {
        _engine->startRealm(text(address));
    });
}

- (BOOL)startServer:(NSString *)address error:(NSError **)error {
    return guarded(error, [&] {
        _engine->startServer(text(address));
    });
}

- (void)stop {
    _engine->stop();
}

- (NSString *)validateResourcePack:(NSString *)path error:(NSError **)error {
    std::string result;
    const BOOL succeeded = guarded(error, [&] {
        result = _engine->validateResourcePack(text(path));
    });
    return succeeded ? objcString(result) : @"";
}

@end

void MobileapiApplyMemoryBudget(int64_t megabytes) {
    solar::mobile::applyMemoryBudget(megabytes);
}

NSString *MobileapiMemoryReport(void) {
    return objcString(solar::mobile::memoryReport());
}

MobileapiEngine *MobileapiNewEngine(NSString *dataDirectory) {
    return [[MobileapiEngine alloc] init:dataDirectory];
}

MobileapiEngine *MobileapiNewEngineWithCredentialStore(NSString *dataDirectory, id<MobileapiCredentialStore> store) {
    return [[MobileapiEngine alloc] initWithCredentialStore:dataDirectory store:store];
}

void MobileapiReleaseMemory(void) {
    solar::mobile::releaseMemory();
}
