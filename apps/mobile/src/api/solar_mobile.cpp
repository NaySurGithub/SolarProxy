#include "solar/mobile/api/solar_mobile.h"

#include "solar/core/I18n.h"
#include "solar/core/JsonWriter.h"
#include "solar/mobile/api/CallbackCredentialStore.h"
#include "solar/mobile/engine/Memory.h"
#include "solar/mobile/engine/MobileEngine.h"
#include "solar/services/website/Changelog.h"

#include "Protocol/ProtocolInfo.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <string>

struct solar_engine {
    std::unique_ptr<solar::mobile::MobileEngine> engine;
};

namespace {

using solar::mobile::CallbackCredentialStore;
using solar::mobile::MobileEngine;

char *duplicate(const std::string &value) {
    auto *copy = static_cast<char *>(std::malloc(value.size() + 1));
    if (copy != nullptr) {
        std::memcpy(copy, value.c_str(), value.size() + 1);
    }
    return copy;
}

std::string text(const char *value) {
    return value == nullptr ? std::string() : std::string(value);
}

template <class Action> char *capture(Action &&action) {
    try {
        action();
        return nullptr;
    } catch (const std::exception &error) {
        return duplicate(error.what());
    } catch (...) {
        return duplicate("Unknown engine error");
    }
}

template <class Action> char *value(Action &&action) {
    try {
        return duplicate(action());
    } catch (...) {
        return duplicate("");
    }
}

solar_engine *create(const char *dataDirectory, std::shared_ptr<solar::mobile::CredentialStore> store, char **error) {
    try {
        auto handle = std::make_unique<solar_engine>();
        handle->engine = std::make_unique<MobileEngine>(text(dataDirectory), std::move(store));
        return handle.release();
    } catch (const std::exception &failure) {
        if (error != nullptr) {
            *error = duplicate(failure.what());
        }
        return nullptr;
    }
}

}

extern "C" {

void solar_string_free(char *value) {
    std::free(value);
}

solar_engine *solar_engine_create(const char *data_directory, char **error) {
    return create(data_directory, nullptr, error);
}

solar_engine *solar_engine_create_with_credential_store(const char *data_directory, solar_credential_store store,
                                                        char **error) {
    return create(data_directory, std::make_shared<CallbackCredentialStore>(store), error);
}

void solar_engine_destroy(solar_engine *engine) {
    delete engine;
}

void solar_engine_set_credential_store(solar_engine *engine, const solar_credential_store *store) {
    engine->engine->setCredentialStore(store == nullptr ? nullptr : std::make_shared<CallbackCredentialStore>(*store));
}

char *solar_engine_authenticate(solar_engine *engine) {
    return capture([engine] {
        engine->engine->authenticate();
    });
}

char *solar_engine_import_account(solar_engine *engine, const char *refresh_token) {
    return capture([engine, refresh_token] {
        engine->engine->importAccount(refresh_token == nullptr ? "" : refresh_token);
    });
}

void solar_engine_cancel_authentication(solar_engine *engine) {
    engine->engine->cancelAuthentication();
}

char *solar_engine_next_event(solar_engine *engine) {
    return value([engine] {
        return engine->engine->nextEvent();
    });
}

char *solar_engine_auth_environment_status(solar_engine *engine) {
    return value([engine] {
        return engine->engine->authEnvironmentStatus();
    });
}

char *solar_engine_accounts(solar_engine *engine) {
    return value([engine] {
        return engine->engine->accounts();
    });
}

char *solar_engine_select_account(solar_engine *engine, const char *id) {
    return capture([engine, id] {
        engine->engine->selectAccount(text(id));
    });
}

char *solar_engine_delete_account(solar_engine *engine, const char *id) {
    return capture([engine, id] {
        engine->engine->deleteAccount(text(id));
    });
}

void solar_engine_logout(solar_engine *engine) {
    engine->engine->logout();
}

char *solar_engine_ping_servers(solar_engine *engine, const char *payload) {
    return value([engine, payload] {
        return engine->engine->pingServers(text(payload));
    });
}

char *solar_engine_friends(solar_engine *engine) {
    return value([engine] {
        return engine->engine->friends();
    });
}

char *solar_engine_realms(solar_engine *engine) {
    return value([engine] {
        return engine->engine->realms();
    });
}

char *solar_engine_local_address(solar_engine *engine) {
    return value([engine] {
        return engine->engine->localAddress();
    });
}

char *solar_engine_start_server(solar_engine *engine, const char *address) {
    return capture([engine, address] {
        engine->engine->startServer(text(address));
    });
}

char *solar_engine_start_realm(solar_engine *engine, const char *address) {
    return capture([engine, address] {
        engine->engine->startRealm(text(address));
    });
}

char *solar_engine_start_friend(solar_engine *engine, const char *address) {
    return capture([engine, address] {
        engine->engine->startFriend(text(address));
    });
}

void solar_engine_stop(solar_engine *engine) {
    engine->engine->stop();
}

void solar_engine_close(solar_engine *engine) {
    engine->engine->close();
}

char *solar_engine_proxy_status(solar_engine *engine) {
    return value([engine] {
        return engine->engine->proxyStatus();
    });
}

char *solar_engine_run_chat_line(solar_engine *engine, const char *line) {
    return capture([engine, line] {
        engine->engine->runChatLine(text(line));
    });
}

char *solar_engine_device_profiles(solar_engine *engine) {
    return value([engine] {
        return engine->engine->deviceProfiles();
    });
}

char *solar_engine_device_profile(solar_engine *engine) {
    return value([engine] {
        return engine->engine->deviceProfile();
    });
}

char *solar_engine_set_device_profile(solar_engine *engine, const char *name) {
    return capture([engine, name] {
        engine->engine->setDeviceProfile(text(name));
    });
}

char *solar_engine_custom_servers(solar_engine *engine) {
    return value([engine] {
        return engine->engine->customServers();
    });
}

char *solar_engine_recent_servers(solar_engine *engine) {
    return value([engine] {
        return engine->engine->recentServers();
    });
}

char *solar_engine_add_custom_server(solar_engine *engine, const char *address) {
    return capture([engine, address] {
        engine->engine->addCustomServer(text(address));
    });
}

char *solar_engine_remove_custom_server(solar_engine *engine, const char *address) {
    return capture([engine, address] {
        engine->engine->removeCustomServer(text(address));
    });
}

char *solar_engine_record_recent_server(solar_engine *engine, const char *address) {
    return capture([engine, address] {
        engine->engine->recordRecentServer(text(address));
    });
}

char *solar_engine_clear_recent_servers(solar_engine *engine) {
    return capture([engine] {
        engine->engine->clearRecentServers();
    });
}

char *solar_engine_set_skin(solar_engine *engine, const uint8_t *rgba, size_t size, const char *arm_size) {
    return capture([engine, rgba, size, arm_size] {
        const std::string pixels = rgba == nullptr ? std::string() : std::string(reinterpret_cast<const char *>(rgba), size);
        engine->engine->setSkin(pixels, text(arm_size));
    });
}

int solar_engine_has_custom_skin(solar_engine *engine) {
    return engine->engine->hasCustomSkin() ? 1 : 0;
}

char *solar_engine_skin_arm_size(solar_engine *engine) {
    return value([engine] {
        return engine->engine->skinArmSize();
    });
}

char *solar_engine_modules(solar_engine *engine) {
    return value([engine] {
        return engine->engine->modules();
    });
}

int solar_engine_modules_available(solar_engine *engine) {
    return engine->engine->modulesAvailable() ? 1 : 0;
}

char *solar_engine_set_module_enabled(solar_engine *engine, const char *id, int enabled) {
    return capture([engine, id, enabled] {
        engine->engine->setModuleEnabled(text(id), enabled != 0);
    });
}

char *solar_engine_module_settings(solar_engine *engine, const char *id) {
    return value([engine, id] {
        return engine->engine->moduleSettings(text(id));
    });
}

char *solar_engine_set_module_setting(solar_engine *engine, const char *id, const char *key, const char *encoded) {
    return capture([engine, id, key, encoded] {
        engine->engine->setModuleSetting(text(id), text(key), text(encoded));
    });
}

char *solar_engine_set_language(solar_engine *engine, const char *code) {
    return capture([engine, code] {
        engine->engine->setLanguage(text(code));
    });
}

char *solar_engine_set_resource_pack_paths(solar_engine *engine, const char *payload) {
    return capture([engine, payload] {
        engine->engine->setResourcePackPaths(text(payload));
    });
}

char *solar_engine_resource_pack_paths(solar_engine *engine) {
    return value([engine] {
        return engine->engine->resourcePackPaths();
    });
}

char *solar_engine_set_schematic(solar_engine *engine, const char *path, int legacy_grass) {
    return capture([engine, path, legacy_grass] {
        engine->engine->setSchematic(text(path), legacy_grass != 0);
    });
}

void solar_engine_clear_schematic(solar_engine *engine) {
    engine->engine->clearSchematic();
}

char *solar_engine_schematic_info(solar_engine *engine) {
    return value([engine] {
        return engine->engine->schematicInfo();
    });
}

char *solar_engine_validate_resource_pack(solar_engine *engine, const char *path, char **error) {
    std::string result;
    char *failure = capture([engine, path, &result] {
        result = engine->engine->validateResourcePack(text(path));
    });
    if (failure != nullptr) {
        if (error != nullptr) {
            *error = failure;
        } else {
            std::free(failure);
        }
        return nullptr;
    }
    return duplicate(result);
}

char *solar_translate(const char *language, const char *english) {
    return duplicate(solar::i18n::translate(solar::i18n::normalize(text(language)), text(english)));
}

char *solar_languages(void) {
    std::string result = "[";
    for (const auto &language : solar::i18n::languages()) {
        result += (result.size() == 1 ? "" : ",") +
                  solar::json_writer::Object().string("code", language.code).string("name", language.name).str();
    }
    return duplicate(result + "]");
}

char *solar_normalize_language(const char *code) {
    return duplicate(solar::i18n::normalize(text(code)));
}

char *solar_version(void) {
    return duplicate(SOLAR_VERSION);
}

char *solar_minecraft_version(void) {
    return duplicate(ProtocolInfo::MINECRAFT_VERSION_NETWORK);
}

char *solar_update_available(void) {
    return value([] {
        return solar::Changelog::instance().updateAvailable(SOLAR_VERSION).value_or("");
    });
}

void solar_apply_memory_budget(int64_t megabytes) {
    solar::mobile::applyMemoryBudget(megabytes);
}

void solar_release_memory(void) {
    solar::mobile::releaseMemory();
}

char *solar_memory_report(void) {
    return duplicate(solar::mobile::memoryReport());
}

}
