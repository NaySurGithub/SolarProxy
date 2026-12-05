#ifndef SOLAR_MOBILE_H
#define SOLAR_MOBILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct solar_engine solar_engine;

typedef struct solar_credential_store {
    void *context;
    int (*load)(void *context, const char *key, uint8_t **data, size_t *size);
    int (*store)(void *context, const char *key, const uint8_t *data, size_t size);
    int (*remove)(void *context, const char *key);
    void (*release)(void *context);
} solar_credential_store;

void solar_string_free(char *value);

solar_engine *solar_engine_create(const char *data_directory, char **error);
solar_engine *solar_engine_create_with_credential_store(const char *data_directory, solar_credential_store store,
                                                        char **error);
void solar_engine_destroy(solar_engine *engine);
void solar_engine_set_credential_store(solar_engine *engine, const solar_credential_store *store);

char *solar_engine_authenticate(solar_engine *engine);
char *solar_engine_import_account(solar_engine *engine, const char *refresh_token);
void solar_engine_cancel_authentication(solar_engine *engine);
char *solar_engine_next_event(solar_engine *engine);
char *solar_engine_auth_environment_status(solar_engine *engine);

char *solar_engine_accounts(solar_engine *engine);
char *solar_engine_select_account(solar_engine *engine, const char *id);
char *solar_engine_delete_account(solar_engine *engine, const char *id);
void solar_engine_logout(solar_engine *engine);

char *solar_engine_ping_servers(solar_engine *engine, const char *payload);
char *solar_engine_friends(solar_engine *engine);
char *solar_engine_realms(solar_engine *engine);
char *solar_engine_local_address(solar_engine *engine);

char *solar_engine_start_server(solar_engine *engine, const char *address);
char *solar_engine_start_realm(solar_engine *engine, const char *address);
char *solar_engine_start_friend(solar_engine *engine, const char *address);
void solar_engine_stop(solar_engine *engine);
void solar_engine_close(solar_engine *engine);
char *solar_engine_proxy_status(solar_engine *engine);
char *solar_engine_run_chat_line(solar_engine *engine, const char *line);

char *solar_engine_device_profiles(solar_engine *engine);
char *solar_engine_device_profile(solar_engine *engine);
char *solar_engine_set_device_profile(solar_engine *engine, const char *name);

char *solar_engine_custom_servers(solar_engine *engine);
char *solar_engine_recent_servers(solar_engine *engine);
char *solar_engine_add_custom_server(solar_engine *engine, const char *address);
char *solar_engine_remove_custom_server(solar_engine *engine, const char *address);
char *solar_engine_record_recent_server(solar_engine *engine, const char *address);
char *solar_engine_clear_recent_servers(solar_engine *engine);

char *solar_engine_set_skin(solar_engine *engine, const uint8_t *rgba, size_t size, const char *arm_size);
int solar_engine_has_custom_skin(solar_engine *engine);
char *solar_engine_skin_arm_size(solar_engine *engine);

char *solar_engine_modules(solar_engine *engine);
int solar_engine_modules_available(solar_engine *engine);
char *solar_engine_set_module_enabled(solar_engine *engine, const char *id, int enabled);
char *solar_engine_module_settings(solar_engine *engine, const char *id);
char *solar_engine_set_module_setting(solar_engine *engine, const char *id, const char *key, const char *encoded);
char *solar_engine_set_language(solar_engine *engine, const char *code);

char *solar_engine_set_resource_pack_paths(solar_engine *engine, const char *payload);
char *solar_engine_resource_pack_paths(solar_engine *engine);
char *solar_engine_set_schematic(solar_engine *engine, const char *path, int legacy_grass);
void solar_engine_clear_schematic(solar_engine *engine);
char *solar_engine_schematic_info(solar_engine *engine);
char *solar_engine_validate_resource_pack(solar_engine *engine, const char *path, char **error);

char *solar_translate(const char *language, const char *english);
char *solar_languages(void);
char *solar_normalize_language(const char *code);

char *solar_version(void);
char *solar_minecraft_version(void);
char *solar_update_available(void);

void solar_apply_memory_budget(int64_t megabytes);
void solar_release_memory(void);
char *solar_memory_report(void);

#ifdef __cplusplus
}
#endif

#endif
