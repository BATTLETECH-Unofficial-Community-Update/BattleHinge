#ifndef BH_CONFIG_H
#define BH_CONFIG_H

#include <stddef.h>

#define BH_MAX_PATH 1024

typedef struct bh_config {
    int enabled;
    char target_assembly[BH_MAX_PATH];
    char mono_dll_search_path[BH_MAX_PATH];
    char mono_dll_search_path_fallback[BH_MAX_PATH];
    int mono_debug_enabled;
    char mono_debug_address[128];
    int mono_debug_suspend;
    char coreclr_platform_subdir[128];
} bh_config;

void bh_config_defaults(bh_config *cfg);
int bh_config_load(const char *ini_path, bh_config *cfg);
void bh_config_apply_env(bh_config *cfg);

int bh_strcasecmp(const char *a, const char *b);
int bh_strncasecmp(const char *a, const char *b, size_t n);
int bh_is_bcl_dll(const char *filename);
void bh_normalize_seps(char *path, char sep);
int bh_is_absolute_path(const char *path);
void bh_join_path(char *out, size_t out_cap, const char *a, const char *b, char sep);

#endif
