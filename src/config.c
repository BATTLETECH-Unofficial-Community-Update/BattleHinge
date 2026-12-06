#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim_whitespace(char *s)
{
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

static int parse_bool(const char *v, int fallback)
{
    if (!v || !v[0]) {
        return fallback;
    }
    if (bh_strcasecmp(v, "true") == 0 || strcmp(v, "1") == 0 || bh_strcasecmp(v, "yes") == 0) {
        return 1;
    }
    if (bh_strcasecmp(v, "false") == 0 || strcmp(v, "0") == 0 || bh_strcasecmp(v, "no") == 0) {
        return 0;
    }
    return fallback;
}

int bh_strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) {
            return ca - cb;
        }
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int bh_strncasecmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb || ca == 0) {
            return ca - cb;
        }
    }
    return 0;
}

int bh_is_bcl_dll(const char *filename)
{
    if (!filename || !filename[0]) {
        return 0;
    }
    return bh_strcasecmp(filename, "System.dll") == 0
        || bh_strncasecmp(filename, "System.", 7) == 0
        || bh_strncasecmp(filename, "Microsoft.", 10) == 0
        || bh_strcasecmp(filename, "netstandard.dll") == 0
        || bh_strcasecmp(filename, "mscorlib.dll") == 0;
}

void bh_normalize_seps(char *path, char sep)
{
    if (!path) {
        return;
    }
    for (char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') {
            *p = sep;
        }
    }
}

int bh_is_absolute_path(const char *path)
{
    if (!path || !path[0]) {
        return 0;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return 1;
    }
    if (isalpha((unsigned char)path[0]) && path[1] == ':') {
        return 1;
    }
    return 0;
}

void bh_join_path(char *out, size_t out_cap, const char *a, const char *b, char sep)
{
    if (!out || out_cap == 0) {
        return;
    }
    if (!b || !b[0]) {
        snprintf(out, out_cap, "%s", a ? a : "");
        bh_normalize_seps(out, sep);
        return;
    }
    if (!a || !a[0] || bh_is_absolute_path(b)) {
        snprintf(out, out_cap, "%s", b);
        bh_normalize_seps(out, sep);
        return;
    }
    size_t alen = strlen(a);
    while (alen > 0 && (a[alen - 1] == '/' || a[alen - 1] == '\\')) {
        alen--;
    }
    while (*b == '/' || *b == '\\') {
        b++;
    }
    snprintf(out, out_cap, "%.*s%c%s", (int)alen, a, sep, b);
    bh_normalize_seps(out, sep);
}

void bh_config_defaults(bh_config *cfg)
{
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = 1;
    snprintf(cfg->target_assembly, sizeof(cfg->target_assembly), "%s", "Mods/ModTek/lib/ModTek.Preloader.dll");
    cfg->mono_dll_search_path[0] = '\0';
    cfg->mono_dll_search_path_fallback[0] = '\0';
    cfg->mono_debug_enabled = 0;
    snprintf(cfg->mono_debug_address, sizeof(cfg->mono_debug_address), "%s", "127.0.0.1:55555");
    cfg->mono_debug_suspend = 0;
    snprintf(cfg->coreclr_platform_subdir, sizeof(cfg->coreclr_platform_subdir), "%s", "coreclr10");
}

int bh_config_load(const char *ini_path, bh_config *cfg)
{
    if (!cfg) {
        return 0;
    }
    bh_config_defaults(cfg);
    if (!ini_path || !ini_path[0]) {
        return 0;
    }

    FILE *f = fopen(ini_path, "r");
    if (!f) {
        return 0;
    }

    char section[64] = "";
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
            s += 3;
        }
        s = trim_whitespace(s);
        if (!s[0] || s[0] == '#' || s[0] == ';') {
            continue;
        }
        if (s[0] == '[') {
            char *end = strchr(s + 1, ']');
            if (end) {
                *end = '\0';
                snprintf(section, sizeof(section), "%s", trim_whitespace(s + 1));
            }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        char *key = trim_whitespace(s);
        char *val = trim_whitespace(eq + 1);

        if (bh_strcasecmp(section, "General") == 0) {
            if (bh_strcasecmp(key, "enabled") == 0) {
                cfg->enabled = parse_bool(val, cfg->enabled);
            } else if (bh_strcasecmp(key, "target_assembly") == 0 && val[0]) {
                snprintf(cfg->target_assembly, sizeof(cfg->target_assembly), "%s", val);
            }
        } else if (bh_strcasecmp(section, "UnityMono") == 0) {
            if (bh_strcasecmp(key, "dll_search_path_override") == 0) {
                snprintf(cfg->mono_dll_search_path, sizeof(cfg->mono_dll_search_path), "%s", val);
            } else if (bh_strcasecmp(key, "dll_search_path_fallback") == 0) {
                snprintf(cfg->mono_dll_search_path_fallback, sizeof(cfg->mono_dll_search_path_fallback), "%s", val);
            } else if (bh_strcasecmp(key, "debug_enabled") == 0) {
                cfg->mono_debug_enabled = parse_bool(val, cfg->mono_debug_enabled);
            } else if (bh_strcasecmp(key, "debug_address") == 0 && val[0]) {
                snprintf(cfg->mono_debug_address, sizeof(cfg->mono_debug_address), "%s", val);
            } else if (bh_strcasecmp(key, "debug_suspend") == 0) {
                cfg->mono_debug_suspend = parse_bool(val, cfg->mono_debug_suspend);
            }
        } else if (bh_strcasecmp(section, "CoreCLR") == 0) {
            if (bh_strcasecmp(key, "platform_lib_dir") == 0 && val[0]) {
                snprintf(cfg->coreclr_platform_subdir, sizeof(cfg->coreclr_platform_subdir), "%s", val);
            }
        }
    }

    fclose(f);
    return 1;
}

void bh_config_apply_env(bh_config *cfg)
{
    if (!cfg) {
        return;
    }
    const char *v;
    if ((v = getenv("DOORSTOP_ENABLED")) != NULL && v[0]) {
        cfg->enabled = parse_bool(v, cfg->enabled);
    }
    if ((v = getenv("DOORSTOP_TARGET_ASSEMBLY")) != NULL && v[0]) {
        snprintf(cfg->target_assembly, sizeof(cfg->target_assembly), "%s", v);
    }
    if ((v = getenv("DOORSTOP_MONO_DLL_SEARCH_PATH_OVERRIDE")) != NULL && v[0]) {
        snprintf(cfg->mono_dll_search_path, sizeof(cfg->mono_dll_search_path), "%s", v);
    }
    if ((v = getenv("BH_MONO_DLL_SEARCH_PATH_FALLBACK")) != NULL && v[0]) {
        snprintf(cfg->mono_dll_search_path_fallback, sizeof(cfg->mono_dll_search_path_fallback), "%s", v);
    }
    if ((v = getenv("DOORSTOP_MONO_DEBUG_ENABLED")) != NULL && v[0]) {
        cfg->mono_debug_enabled = parse_bool(v, cfg->mono_debug_enabled);
    }
    if ((v = getenv("DOORSTOP_MONO_DEBUG_ADDRESS")) != NULL && v[0]) {
        snprintf(cfg->mono_debug_address, sizeof(cfg->mono_debug_address), "%s", v);
    }
    if ((v = getenv("DOORSTOP_MONO_DEBUG_SUSPEND")) != NULL && v[0]) {
        cfg->mono_debug_suspend = parse_bool(v, cfg->mono_debug_suspend);
    }
    if ((v = getenv("BH_CORECLR_PLATFORM_DIR")) != NULL && v[0]) {
        snprintf(cfg->coreclr_platform_subdir, sizeof(cfg->coreclr_platform_subdir), "%s", v);
    }
}
