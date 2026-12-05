package mobileapi;

public final class Engine {
    static {
        System.loadLibrary("solarmobile");
    }

    private final String dataDirectory;
    private long handle;

    public Engine(String dataDirectory) {
        this(dataDirectory, null);
    }

    public Engine(String dataDirectory, CredentialStore store) {
        this.dataDirectory = dataDirectory;
        handle = nativeCreate(dataDirectory, store != null ? store : defaultCredentialStore(dataDirectory));
    }

    public static CredentialStore defaultCredentialStore(String dataDirectory) {
        return new KeystoreCredentialStore(new java.io.File(dataDirectory, "credentials"));
    }

    @Override
    protected void finalize() throws Throwable {
        try {
            release();
        } finally {
            super.finalize();
        }
    }

    public synchronized void release() {
        if (handle != 0) {
            nativeDestroy(handle);
            handle = 0;
        }
    }

    private long handle() {
        if (handle == 0) {
            throw new IllegalStateException("Engine has been released");
        }
        return handle;
    }

    public void setCredentialStore(CredentialStore store) {
        nativeSetCredentialStore(handle(), store != null ? store : defaultCredentialStore(dataDirectory));
    }

    public void prepareAuthentication() throws Exception {
        nativePrepareAuthentication(handle());
    }

    public void authenticatePrepared() throws Exception {
        nativeAuthenticatePrepared(handle());
    }

    public void authenticate() throws Exception {
        nativeAuthenticate(handle());
    }

    public void importAccount(String refreshToken) throws Exception {
        nativeImportAccount(handle(), refreshToken);
    }

    public String refreshAvatar() throws Exception {
        return nativeRefreshAvatar(handle());
    }

    public void cancelAuthentication() {
        nativeCancelAuthentication(handle());
    }

    public String nextEvent() {
        return nativeNextEvent(handle());
    }

    public String authEnvironmentStatus() {
        return nativeAuthEnvironmentStatus(handle());
    }

    public String accounts() {
        return nativeAccounts(handle());
    }

    public void selectAccount(String id) throws Exception {
        nativeSelectAccount(handle(), id);
    }

    public void deleteAccount(String id) throws Exception {
        nativeDeleteAccount(handle(), id);
    }

    public void logout() {
        nativeLogout(handle());
    }

    public String pingServers(String payload) {
        return nativePingServers(handle(), payload);
    }

    public String friends() {
        return nativeFriends(handle());
    }

    public String realms() {
        return nativeRealms(handle());
    }

    public String localAddress() {
        return nativeLocalAddress(handle());
    }

    public void startServer(String address) throws Exception {
        nativeStartServer(handle(), address);
    }

    public void startRealm(String address) throws Exception {
        nativeStartRealm(handle(), address);
    }

    public void startFriend(String address) throws Exception {
        nativeStartFriend(handle(), address);
    }

    public void stop() {
        nativeStop(handle());
    }

    public void close() {
        nativeClose(handle());
    }

    public String deviceProfiles() {
        return nativeDeviceProfiles(handle());
    }

    public String deviceProfile() {
        return nativeDeviceProfile(handle());
    }

    public void setDeviceProfile(String name) throws Exception {
        nativeSetDeviceProfile(handle(), name);
    }

    public String customServers() {
        return nativeCustomServers(handle());
    }

    public String recentServers() {
        return nativeRecentServers(handle());
    }

    public void addCustomServer(String address) throws Exception {
        nativeAddCustomServer(handle(), address);
    }

    public void removeCustomServer(String address) throws Exception {
        nativeRemoveCustomServer(handle(), address);
    }

    public void recordRecentServer(String address) throws Exception {
        nativeRecordRecentServer(handle(), address);
    }

    public void clearRecentServers() throws Exception {
        nativeClearRecentServers(handle());
    }

    public void setSkin(byte[] rgba, String armSize) throws Exception {
        nativeSetSkin(handle(), rgba, armSize);
    }

    public boolean hasCustomSkin() {
        return nativeHasCustomSkin(handle());
    }

    public String skinArmSize() {
        return nativeSkinArmSize(handle());
    }

    public String modules() {
        return nativeModules(handle());
    }

    public boolean modulesAvailable() {
        return nativeModulesAvailable(handle());
    }

    public void setModuleEnabled(String id, boolean enabled) throws Exception {
        nativeSetModuleEnabled(handle(), id, enabled);
    }

    public String moduleSettings(String id) {
        return nativeModuleSettings(handle(), id);
    }

    public void setModuleSetting(String id, String key, String encoded) throws Exception {
        nativeSetModuleSetting(handle(), id, key, encoded);
    }

    public void setLanguage(String code) {
        nativeSetLanguage(handle(), code);
    }

    public void setResourcePackPaths(String payload) throws Exception {
        nativeSetResourcePackPaths(handle(), payload);
    }

    public String resourcePackPaths() {
        return nativeResourcePackPaths(handle());
    }

    public void setSchematic(String path, boolean legacyGrass) throws Exception {
        nativeSetSchematic(handle(), path, legacyGrass);
    }

    public void clearSchematic() {
        nativeClearSchematic(handle());
    }

    public String schematicInfo() {
        return nativeSchematicInfo(handle());
    }

    public String validateResourcePack(String path) throws Exception {
        return nativeValidateResourcePack(handle(), path);
    }

    private static native long nativeCreate(String dataDirectory, CredentialStore store);

    private static native void nativeDestroy(long handle);

    private static native void nativeSetCredentialStore(long handle, CredentialStore store);

    private static native void nativePrepareAuthentication(long handle) throws Exception;
    private static native void nativeAuthenticatePrepared(long handle) throws Exception;
    private static native void nativeAuthenticate(long handle) throws Exception;
    private static native void nativeImportAccount(long handle, String refreshToken) throws Exception;
    private static native String nativeRefreshAvatar(long handle) throws Exception;

    private static native void nativeCancelAuthentication(long handle);

    private static native String nativeNextEvent(long handle);

    private static native String nativeAuthEnvironmentStatus(long handle);

    private static native String nativeAccounts(long handle);

    private static native void nativeSelectAccount(long handle, String id) throws Exception;

    private static native void nativeDeleteAccount(long handle, String id) throws Exception;

    private static native void nativeLogout(long handle);

    private static native String nativePingServers(long handle, String payload);

    private static native String nativeFriends(long handle);

    private static native String nativeRealms(long handle);

    private static native String nativeLocalAddress(long handle);

    private static native void nativeStartServer(long handle, String address) throws Exception;

    private static native void nativeStartRealm(long handle, String address) throws Exception;

    private static native void nativeStartFriend(long handle, String address) throws Exception;

    private static native void nativeStop(long handle);

    private static native void nativeClose(long handle);

    private static native String nativeDeviceProfiles(long handle);

    private static native String nativeDeviceProfile(long handle);

    private static native void nativeSetDeviceProfile(long handle, String name) throws Exception;

    private static native String nativeCustomServers(long handle);

    private static native String nativeRecentServers(long handle);

    private static native void nativeAddCustomServer(long handle, String address) throws Exception;

    private static native void nativeRemoveCustomServer(long handle, String address) throws Exception;

    private static native void nativeRecordRecentServer(long handle, String address) throws Exception;

    private static native void nativeClearRecentServers(long handle) throws Exception;

    private static native void nativeSetSkin(long handle, byte[] rgba, String armSize) throws Exception;

    private static native boolean nativeHasCustomSkin(long handle);

    private static native String nativeSkinArmSize(long handle);

    private static native String nativeModules(long handle);

    private static native boolean nativeModulesAvailable(long handle);

    private static native void nativeSetModuleEnabled(long handle, String id, boolean enabled) throws Exception;

    private static native String nativeModuleSettings(long handle, String id);

    private static native void nativeSetModuleSetting(long handle, String id, String key, String encoded)
            throws Exception;

    private static native void nativeSetLanguage(long handle, String code);

    private static native void nativeSetResourcePackPaths(long handle, String payload) throws Exception;

    private static native String nativeResourcePackPaths(long handle);

    private static native void nativeSetSchematic(long handle, String path, boolean legacyGrass) throws Exception;

    private static native void nativeClearSchematic(long handle);

    private static native String nativeSchematicInfo(long handle);

    private static native String nativeValidateResourcePack(long handle, String path) throws Exception;
}
