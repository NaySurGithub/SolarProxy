#ifndef SOLAR_MOBILEAPI_OBJC_H
#define SOLAR_MOBILEAPI_OBJC_H

@import Foundation;

NS_ASSUME_NONNULL_BEGIN

NS_SWIFT_NAME(MobileapiCredentialStoreProtocol)
@protocol MobileapiCredentialStore <NSObject>
- (BOOL)delete:(NSString *_Nullable)key error:(NSError *_Nullable *_Nullable)error;
- (NSData *_Nullable)load:(NSString *_Nullable)key error:(NSError *_Nullable *_Nullable)error;
- (BOOL)store:(NSString *_Nullable)key data:(NSData *_Nullable)data error:(NSError *_Nullable *_Nullable)error;
@end

@interface MobileapiEngine : NSObject

- (nullable instancetype)init:(NSString *_Nullable)dataDirectory;
- (nullable instancetype)initWithCredentialStore:(NSString *_Nullable)dataDirectory
                                           store:(id<MobileapiCredentialStore> _Nullable)store;

- (NSString *)accounts;
- (BOOL)addCustomServer:(NSString *_Nullable)address error:(NSError *_Nullable *_Nullable)error;
- (NSString *)authEnvironmentStatus;
- (BOOL)authenticate:(NSError *_Nullable *_Nullable)error;
- (BOOL)importAccount:(NSString *_Nullable)refreshToken error:(NSError *_Nullable *_Nullable)error;
- (void)cancelAuthentication;
- (BOOL)clearRecentServers:(NSError *_Nullable *_Nullable)error;
- (void)clearSchematic;
- (void)close;
- (NSString *)customServers;
- (BOOL)deleteAccount:(NSString *_Nullable)id_ error:(NSError *_Nullable *_Nullable)error;
- (NSString *)deviceProfile;
- (NSString *)deviceProfiles;
- (NSString *)friends;
- (BOOL)hasCustomSkin;
- (NSString *)localAddress;
- (void)logout;
- (NSString *)moduleSettings:(NSString *_Nullable)id_;
- (NSString *)modules;
- (BOOL)modulesAvailable;
- (NSString *)nextEvent;
- (NSString *)pingServers:(NSString *_Nullable)payload;
- (NSString *)realms;
- (NSString *)recentServers;
- (BOOL)recordRecentServer:(NSString *_Nullable)address error:(NSError *_Nullable *_Nullable)error;
- (BOOL)removeCustomServer:(NSString *_Nullable)address error:(NSError *_Nullable *_Nullable)error;
- (NSString *)resourcePackPaths;
- (NSString *)schematicInfo;
- (BOOL)selectAccount:(NSString *_Nullable)id_ error:(NSError *_Nullable *_Nullable)error;
- (void)setCredentialStore:(id<MobileapiCredentialStore> _Nullable)store;
- (BOOL)setDeviceProfile:(NSString *_Nullable)name error:(NSError *_Nullable *_Nullable)error;
- (BOOL)setModuleEnabled:(NSString *_Nullable)id_ enabled:(BOOL)enabled error:(NSError *_Nullable *_Nullable)error;
- (BOOL)setModuleSetting:(NSString *_Nullable)id_
                     key:(NSString *_Nullable)key
                 encoded:(NSString *_Nullable)encoded
                   error:(NSError *_Nullable *_Nullable)error;
- (void)setLanguage:(NSString *_Nullable)code;
- (BOOL)setResourcePackPaths:(NSString *_Nullable)payload error:(NSError *_Nullable *_Nullable)error;
- (BOOL)setSchematic:(NSString *_Nullable)path
         legacyGrass:(BOOL)legacyGrass
               error:(NSError *_Nullable *_Nullable)error;
- (BOOL)setSkin:(NSData *_Nullable)rgba armSize:(NSString *_Nullable)armSize error:(NSError *_Nullable *_Nullable)error;
- (NSString *)skinArmSize;
- (BOOL)startFriend:(NSString *_Nullable)address error:(NSError *_Nullable *_Nullable)error;
- (BOOL)startRealm:(NSString *_Nullable)address error:(NSError *_Nullable *_Nullable)error;
- (BOOL)startServer:(NSString *_Nullable)address error:(NSError *_Nullable *_Nullable)error;
- (void)stop;
- (NSString *)validateResourcePack:(NSString *_Nullable)path error:(NSError *_Nullable *_Nullable)error;

@end

FOUNDATION_EXPORT void MobileapiApplyMemoryBudget(int64_t megabytes);
FOUNDATION_EXPORT NSString *MobileapiMemoryReport(void);
FOUNDATION_EXPORT MobileapiEngine *_Nullable MobileapiNewEngine(NSString *_Nullable dataDirectory);
FOUNDATION_EXPORT MobileapiEngine *_Nullable MobileapiNewEngineWithCredentialStore(
    NSString *_Nullable dataDirectory, id<MobileapiCredentialStore> _Nullable store);
FOUNDATION_EXPORT void MobileapiReleaseMemory(void);

NS_ASSUME_NONNULL_END

#endif
