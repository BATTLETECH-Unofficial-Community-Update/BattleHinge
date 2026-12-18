#ifndef BH_CONFIG_H
#define BH_CONFIG_H

#include <stddef.h>
#include <stdio.h>

#define BH_MAX_PATH 1024
#define BH_MAX_PATH_LIST 1024
#define BH_MAX_ASSEMBLY_PATH_RULES 32
#define BH_CONFIG_FILENAME "battlehinge_config.ini"
#define BH_DEFAULT_MONO_DEBUG_ADDRESS "127.0.0.1:55555"

#define BH_ENTRYPOINT_NAMESPACE "Doorstop"
#define BH_ENTRYPOINT_CLASS "Entrypoint"
#define BH_ENTRYPOINT_METHOD "Start"
#define BH_ENTRYPOINT_TYPE BH_ENTRYPOINT_NAMESPACE "." BH_ENTRYPOINT_CLASS
#define BH_ENTRYPOINT_FULL_NAME BH_ENTRYPOINT_TYPE "." BH_ENTRYPOINT_METHOD

#define BH_CORECLR_MANAGED_DIRS \
    "Managed,Data/Managed,BattleTech_Data/Managed"
#define BH_CORECLR_TPA_ALLOWLIST { "System.Private.CoreLib.dll" }

typedef struct bh_assembly_path_rule {
    char key[64];
    char value[BH_MAX_PATH_LIST];
} bh_assembly_path_rule;

typedef struct bh_config {
    int enabled;
    char target_assembly[BH_MAX_PATH];
    int mono_debug_enabled;
    char mono_debug_address[128];
    int mono_debug_suspend;
    bh_assembly_path_rule assembly_path_rules[BH_MAX_ASSEMBLY_PATH_RULES];
    int assembly_path_rule_count;
} bh_config;

typedef struct bh_effective_paths {
    char override_paths[BH_MAX_PATH_LIST];
    char fallback_paths[BH_MAX_PATH_LIST];
    int override_from_assembly_paths;
    int fallback_from_assembly_paths;
} bh_effective_paths;

typedef void (*bh_resolve_single_path_fn)(const char *raw, char *out, size_t out_cap);
typedef int (*bh_dir_exists_fn)(const char *path);

void bh_config_defaults(bh_config *cfg);
int bh_config_load(const char *ini_path, bh_config *cfg);

int bh_detect_unity_version_buffer(const unsigned char *buf, size_t len, char *out, size_t out_cap);
int bh_detect_unity_version_stream(FILE *f, char *out, size_t out_cap);
int bh_detect_unity_version_file(const char *path, char *out, size_t out_cap);

int bh_config_resolve_assembly_paths(
    const bh_config *cfg,
    const char *unity_version,
    const char *mode,
    char *out,
    size_t out_cap
);

void bh_resolve_path_list(
    const char *csv_paths,
    const char *base_dir,
    char path_sep,
    char list_sep,
    bh_resolve_single_path_fn custom_resolver,
    char *out,
    size_t out_cap
);

void bh_resolve_effective_paths(
    const bh_config *cfg,
    const char *unity_version,
    const char *game_dir,
    char path_sep,
    char list_sep,
    bh_resolve_single_path_fn custom_resolver,
    bh_effective_paths *out
);

int bh_select_managed_dir(
    const char *base_dir,
    char path_sep,
    bh_dir_exists_fn dir_exists,
    char *out,
    size_t out_cap
);

int bh_strcasecmp(const char *a, const char *b);
int bh_strncasecmp(const char *a, const char *b, size_t n);
void bh_normalize_seps(char *path, char sep);
int bh_is_absolute_path(const char *path);
void bh_join_path(char *out, size_t out_cap, const char *a, const char *b, char sep);

#endif
