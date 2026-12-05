#include "solar/mobile/engine/Memory.h"
#include "solar/mobile/engine/MobileEngine.h"

#include <jni.h>

#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using solar::mobile::CredentialStore;
using solar::mobile::MobileEngine;

JavaVM *javaVm = nullptr;

class ThreadEnvironment {
public:
    ThreadEnvironment() {
        if (javaVm->GetEnv(reinterpret_cast<void **>(&environment_), JNI_VERSION_1_6) == JNI_EDETACHED) {
            javaVm->AttachCurrentThread(&environment_, nullptr);
            attached_ = true;
        }
    }

    ~ThreadEnvironment() {
        if (attached_) {
            javaVm->DetachCurrentThread();
        }
    }

    ThreadEnvironment(const ThreadEnvironment &) = delete;
    ThreadEnvironment &operator=(const ThreadEnvironment &) = delete;

    JNIEnv *operator->() const {
        return environment_;
    }

    JNIEnv *get() const {
        return environment_;
    }

private:
    JNIEnv *environment_ = nullptr;
    bool attached_ = false;
};

void rethrowJavaException(JNIEnv *environment, const std::string &operation) {
    if (environment->ExceptionCheck()) {
        environment->ExceptionClear();
        throw std::runtime_error("Credential store failed to " + operation);
    }
}

class JavaCredentialStore final : public CredentialStore {
public:
    JavaCredentialStore(JNIEnv *environment, jobject store) : store_(environment->NewGlobalRef(store)) {
        jclass type = environment->GetObjectClass(store);
        load_ = environment->GetMethodID(type, "load", "(Ljava/lang/String;)[B");
        store_method_ = environment->GetMethodID(type, "store", "(Ljava/lang/String;[B)V");
        delete_ = environment->GetMethodID(type, "delete", "(Ljava/lang/String;)V");
        environment->DeleteLocalRef(type);
    }

    ~JavaCredentialStore() override {
        ThreadEnvironment environment;
        environment->DeleteGlobalRef(store_);
    }

    JavaCredentialStore(const JavaCredentialStore &) = delete;
    JavaCredentialStore &operator=(const JavaCredentialStore &) = delete;

    std::optional<std::string> load(const std::string &key) override {
        ThreadEnvironment environment;
        jstring name = environment->NewStringUTF(key.c_str());
        auto data = static_cast<jbyteArray>(environment->CallObjectMethod(store_, load_, name));
        environment->DeleteLocalRef(name);
        rethrowJavaException(environment.get(), "load " + key);
        if (data == nullptr) {
            return std::nullopt;
        }
        const auto length = environment->GetArrayLength(data);
        std::string value(static_cast<size_t>(length), '\0');
        environment->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte *>(value.data()));
        environment->DeleteLocalRef(data);
        return value;
    }

    void store(const std::string &key, const std::string &data) override {
        ThreadEnvironment environment;
        jstring name = environment->NewStringUTF(key.c_str());
        jbyteArray bytes = environment->NewByteArray(static_cast<jsize>(data.size()));
        environment->SetByteArrayRegion(bytes, 0, static_cast<jsize>(data.size()),
                                        reinterpret_cast<const jbyte *>(data.data()));
        environment->CallVoidMethod(store_, store_method_, name, bytes);
        environment->DeleteLocalRef(bytes);
        environment->DeleteLocalRef(name);
        rethrowJavaException(environment.get(), "save " + key);
    }

    void remove(const std::string &key) override {
        ThreadEnvironment environment;
        jstring name = environment->NewStringUTF(key.c_str());
        environment->CallVoidMethod(store_, delete_, name);
        environment->DeleteLocalRef(name);
        rethrowJavaException(environment.get(), "delete " + key);
    }

private:
    jobject store_;
    jmethodID load_ = nullptr;
    jmethodID store_method_ = nullptr;
    jmethodID delete_ = nullptr;
};

MobileEngine &engineOf(jlong handle) {
    return *reinterpret_cast<MobileEngine *>(static_cast<intptr_t>(handle));
}

std::string text(JNIEnv *environment, jstring value) {
    if (value == nullptr) {
        return {};
    }
    const char *characters = environment->GetStringUTFChars(value, nullptr);
    std::string result(characters == nullptr ? "" : characters);
    environment->ReleaseStringUTFChars(value, characters);
    return result;
}

jstring javaString(JNIEnv *environment, const std::string &value) {
    return environment->NewStringUTF(value.c_str());
}

void throwJava(JNIEnv *environment, const char *message) {
    jclass type = environment->FindClass("java/lang/Exception");
    environment->ThrowNew(type, message);
    environment->DeleteLocalRef(type);
}

void guarded(JNIEnv *environment, const std::function<void()> &action) {
    try {
        action();
    } catch (const std::exception &error) {
        throwJava(environment, error.what());
    } catch (...) {
        throwJava(environment, "Unknown engine error");
    }
}

jstring guardedString(JNIEnv *environment, const std::function<std::string()> &action) {
    try {
        return javaString(environment, action());
    } catch (const std::exception &) {
        return javaString(environment, "");
    }
}

std::shared_ptr<CredentialStore> credentialStore(JNIEnv *environment, jobject store) {
    if (store == nullptr) {
        return nullptr;
    }
    return std::make_shared<JavaCredentialStore>(environment, store);
}

}

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *) {
    javaVm = vm;
    return JNI_VERSION_1_6;
}

JNIEXPORT jlong JNICALL Java_mobileapi_Engine_nativeCreate(JNIEnv *environment, jclass, jstring directory,
                                                           jobject store) {
    try {
        auto *engine = new MobileEngine(text(environment, directory), credentialStore(environment, store));
        return static_cast<jlong>(reinterpret_cast<intptr_t>(engine));
    } catch (const std::exception &error) {
        jclass type = environment->FindClass("java/lang/RuntimeException");
        environment->ThrowNew(type, error.what());
        environment->DeleteLocalRef(type);
        return 0;
    }
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeDestroy(JNIEnv *, jclass, jlong handle) {
    delete reinterpret_cast<MobileEngine *>(static_cast<intptr_t>(handle));
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetCredentialStore(JNIEnv *environment, jclass, jlong handle,
                                                                      jobject store) {
    guarded(environment, [&] {
        engineOf(handle).setCredentialStore(credentialStore(environment, store));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativePrepareAuthentication(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] { engineOf(handle).prepareAuthentication(); });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeAuthenticatePrepared(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] { engineOf(handle).authenticate(true); });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeAuthenticate(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] {
        engineOf(handle).authenticate();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeImportAccount(JNIEnv *environment, jclass, jlong handle,
                                                                 jstring refreshToken) {
    guarded(environment, [&] { engineOf(handle).importAccount(text(environment, refreshToken)); });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeRefreshAvatar(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] { return engineOf(handle).refreshAvatar(); });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeCancelAuthentication(JNIEnv *, jclass, jlong handle) {
    engineOf(handle).cancelAuthentication();
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeNextEvent(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).nextEvent();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeAuthEnvironmentStatus(JNIEnv *environment, jclass,
                                                                            jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).authEnvironmentStatus();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeAccounts(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).accounts();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSelectAccount(JNIEnv *environment, jclass, jlong handle,
                                                                 jstring id) {
    guarded(environment, [&] {
        engineOf(handle).selectAccount(text(environment, id));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeDeleteAccount(JNIEnv *environment, jclass, jlong handle,
                                                                 jstring id) {
    guarded(environment, [&] {
        engineOf(handle).deleteAccount(text(environment, id));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeLogout(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] {
        engineOf(handle).logout();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativePingServers(JNIEnv *environment, jclass, jlong handle,
                                                                  jstring payload) {
    return guardedString(environment, [&] {
        return engineOf(handle).pingServers(text(environment, payload));
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeFriends(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).friends();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeRealms(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).realms();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeLocalAddress(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).localAddress();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeStartServer(JNIEnv *environment, jclass, jlong handle,
                                                               jstring address) {
    guarded(environment, [&] {
        engineOf(handle).startServer(text(environment, address));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeStartRealm(JNIEnv *environment, jclass, jlong handle,
                                                              jstring address) {
    guarded(environment, [&] {
        engineOf(handle).startRealm(text(environment, address));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeStartFriend(JNIEnv *environment, jclass, jlong handle,
                                                               jstring address) {
    guarded(environment, [&] {
        engineOf(handle).startFriend(text(environment, address));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeStop(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] {
        engineOf(handle).stop();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeClose(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] {
        engineOf(handle).close();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeDeviceProfiles(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).deviceProfiles();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeDeviceProfile(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).deviceProfile();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetDeviceProfile(JNIEnv *environment, jclass, jlong handle,
                                                                    jstring name) {
    guarded(environment, [&] {
        engineOf(handle).setDeviceProfile(text(environment, name));
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeCustomServers(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).customServers();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeRecentServers(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).recentServers();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeAddCustomServer(JNIEnv *environment, jclass, jlong handle,
                                                                   jstring address) {
    guarded(environment, [&] {
        engineOf(handle).addCustomServer(text(environment, address));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeRemoveCustomServer(JNIEnv *environment, jclass, jlong handle,
                                                                      jstring address) {
    guarded(environment, [&] {
        engineOf(handle).removeCustomServer(text(environment, address));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeRecordRecentServer(JNIEnv *environment, jclass, jlong handle,
                                                                      jstring address) {
    guarded(environment, [&] {
        engineOf(handle).recordRecentServer(text(environment, address));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeClearRecentServers(JNIEnv *environment, jclass, jlong handle) {
    guarded(environment, [&] {
        engineOf(handle).clearRecentServers();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetSkin(JNIEnv *environment, jclass, jlong handle,
                                                           jbyteArray rgba, jstring armSize) {
    guarded(environment, [&] {
        std::string pixels;
        if (rgba != nullptr) {
            const auto length = environment->GetArrayLength(rgba);
            pixels.resize(static_cast<size_t>(length));
            environment->GetByteArrayRegion(rgba, 0, length, reinterpret_cast<jbyte *>(pixels.data()));
        }
        engineOf(handle).setSkin(pixels, text(environment, armSize));
    });
}

JNIEXPORT jboolean JNICALL Java_mobileapi_Engine_nativeHasCustomSkin(JNIEnv *, jclass, jlong handle) {
    return engineOf(handle).hasCustomSkin() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeSkinArmSize(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).skinArmSize();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeModules(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).modules();
    });
}

JNIEXPORT jboolean JNICALL Java_mobileapi_Engine_nativeModulesAvailable(JNIEnv *, jclass, jlong handle) {
    return engineOf(handle).modulesAvailable() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetModuleEnabled(JNIEnv *environment, jclass, jlong handle,
                                                                    jstring id, jboolean enabled) {
    guarded(environment, [&] {
        engineOf(handle).setModuleEnabled(text(environment, id), enabled == JNI_TRUE);
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeModuleSettings(JNIEnv *environment, jclass, jlong handle,
                                                                     jstring id) {
    return guardedString(environment, [&] {
        return engineOf(handle).moduleSettings(text(environment, id));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetModuleSetting(JNIEnv *environment, jclass, jlong handle,
                                                                    jstring id, jstring key, jstring encoded) {
    guarded(environment, [&] {
        engineOf(handle).setModuleSetting(text(environment, id), text(environment, key), text(environment, encoded));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetLanguage(JNIEnv *environment, jclass, jlong handle,
                                                               jstring code) {
    guarded(environment, [&] {
        engineOf(handle).setLanguage(text(environment, code));
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetResourcePackPaths(JNIEnv *environment, jclass, jlong handle,
                                                                        jstring payload) {
    guarded(environment, [&] {
        engineOf(handle).setResourcePackPaths(text(environment, payload));
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeResourcePackPaths(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).resourcePackPaths();
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeSetSchematic(JNIEnv *environment, jclass, jlong handle,
                                                                jstring path, jboolean legacyGrass) {
    guarded(environment, [&] {
        engineOf(handle).setSchematic(text(environment, path), legacyGrass == JNI_TRUE);
    });
}

JNIEXPORT void JNICALL Java_mobileapi_Engine_nativeClearSchematic(JNIEnv *, jclass, jlong handle) {
    engineOf(handle).clearSchematic();
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeSchematicInfo(JNIEnv *environment, jclass, jlong handle) {
    return guardedString(environment, [&] {
        return engineOf(handle).schematicInfo();
    });
}

JNIEXPORT jstring JNICALL Java_mobileapi_Engine_nativeValidateResourcePack(JNIEnv *environment, jclass,
                                                                           jlong handle, jstring path) {
    std::string result;
    bool succeeded = false;
    guarded(environment, [&] {
        result = engineOf(handle).validateResourcePack(text(environment, path));
        succeeded = true;
    });
    return succeeded ? javaString(environment, result) : nullptr;
}

JNIEXPORT void JNICALL Java_mobileapi_Mobileapi_applyMemoryBudget(JNIEnv *, jclass, jlong megabytes) {
    solar::mobile::applyMemoryBudget(static_cast<int64_t>(megabytes));
}

JNIEXPORT void JNICALL Java_mobileapi_Mobileapi_releaseMemory(JNIEnv *, jclass) {
    solar::mobile::releaseMemory();
}

JNIEXPORT jstring JNICALL Java_mobileapi_Mobileapi_memoryReport(JNIEnv *environment, jclass) {
    return javaString(environment, solar::mobile::memoryReport());
}

}
