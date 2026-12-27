#ifndef BH_CONFIG_H
#define BH_CONFIG_H

#include <stddef.h>

#define BH_MAX_PATH 1024
#define BH_MAX_LIST 1024
#define BH_CONFIG_FILENAME "battlehinge_config.ini"
#define BH_DEFAULT_MONO_DEBUG_ADDRESS "127.0.0.1:55555"

#define BH_ENTRYPOINT_NAMESPACE "Doorstop"
#define BH_ENTRYPOINT_CLASS "Entrypoint"
#define BH_ENTRYPOINT_METHOD "Start"
#define BH_ENTRYPOINT_TYPE BH_ENTRYPOINT_NAMESPACE "." BH_ENTRYPOINT_CLASS
#define BH_ENTRYPOINT_FULL_NAME BH_ENTRYPOINT_TYPE "." BH_ENTRYPOINT_METHOD

typedef struct bh_config {
    int enabled;
    char target_assembly[BH_MAX_PATH];
    int mono_debug_enabled;
    char mono_debug_address[128];
    int mono_debug_suspend;
    char coreclr_tpa_allowlist[BH_MAX_LIST];
} bh_config;

void bh_config_defaults(bh_config *cfg);
int bh_config_load(const char *ini_path, bh_config *cfg);

int bh_strcasecmp(const char *a, const char *b);
int bh_strncasecmp(const char *a, const char *b, size_t n);
void bh_normalize_seps(char *path, char sep);
int bh_is_absolute_path(const char *path);
void bh_join_path(char *out, size_t out_cap, const char *a, const char *b, char sep);

#endif
