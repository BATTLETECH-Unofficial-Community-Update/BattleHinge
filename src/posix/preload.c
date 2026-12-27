#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "../config.h"
#include "../coreclr_hook.h"
#include "../log.h"
#include "../mono_hook.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#ifdef __APPLE__
#define BH_DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static struct { \
        const void *replacement; \
        const void *replacee; \
    } _bh_interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(unsigned long)&_replacement, \
        (const void *)(unsigned long)&_replacee \
    };
#define BH_CASE_INSENSITIVE_PATHS 1
#else
#define BH_CASE_INSENSITIVE_PATHS 0
#endif

typedef void *(*bh_dlsym_fn)(void *handle, const char *symbol);

static bh_config g_cfg;
static int g_initialized;
static int g_in_init;
static int g_active;

static char g_exe_path[BH_MAX_PATH];
static char g_game_dir[BH_MAX_PATH];
static char g_target_path[BH_MAX_PATH];
static char g_target_dir[BH_MAX_PATH];
static char g_target_asm[256];

static bh_mono_api g_mono_api;
static bh_coreclr_initialize_fn g_real_coreclr_init;
static bh_coreclr_create_delegate_fn g_real_coreclr_create_delegate;

#if defined(__linux__)
static bh_dlsym_fn g_real_dlsym;

static bh_dlsym_fn resolve_real_dlsym(void)
{
    if (g_real_dlsym) {
        return g_real_dlsym;
    }
    static const char *const k_versions[] = {
        "GLIBC_2.34",
        "GLIBC_2.2.5",
        "GLIBC_2.17",
        "GLIBC_2.0"
    };
    for (size_t i = 0; i < sizeof(k_versions) / sizeof(k_versions[0]); i++) {
        void *sym = dlvsym(RTLD_NEXT, "dlsym", k_versions[i]);
        if (sym) {
            g_real_dlsym = (bh_dlsym_fn)sym;
            return g_real_dlsym;
        }
    }
    return NULL;
}

static void *bh_next_sym(void *handle, const char *symbol)
{
    bh_dlsym_fn fn = resolve_real_dlsym();
    return fn ? fn(handle, symbol) : NULL;
}

#else
static void *bh_next_sym(void *handle, const char *symbol)
{
    return dlsym(handle, symbol);
}

#endif

static int posix_path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static void resolve_game_dir(void)
{
    char exe[BH_MAX_PATH] = "";
#ifdef __APPLE__
    uint32_t size = (uint32_t)sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) != 0) {
        exe[0] = '\0';
    }
#else
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
    }
#endif
    snprintf(g_exe_path, sizeof(g_exe_path), "%s", exe);

    char *slash = strrchr(exe, '/');
    if (slash) {
        *slash = '\0';
    }
#ifdef __APPLE__
    /* BattleTech.app/Contents/MacOS -> BattleTech.app/Contents/Resources */
    size_t len = strlen(exe);
    const char *suffix = "/Contents/MacOS";
    size_t slen = strlen(suffix);
    if (len >= slen && strcmp(exe + len - slen, suffix) == 0) {
        snprintf(exe + len - slen, sizeof(exe) - (len - slen), "%s", "/Contents/Resources");
    }
#endif
    snprintf(g_game_dir, sizeof(g_game_dir), "%s", exe[0] ? exe : ".");
}

__attribute__((constructor))
static void bh_posix_init(void)
{
    if (g_initialized || g_in_init) {
        return;
    }
    g_in_init = 1;
    g_initialized = 1;

    resolve_game_dir();

    char log_path[BH_MAX_PATH];
    bh_join_path(log_path, sizeof(log_path), g_game_dir, "battlehinge.log", '/');
    bh_log_init(log_path);

    char ini_path[BH_MAX_PATH];
    bh_join_path(ini_path, sizeof(ini_path), g_game_dir, BH_CONFIG_FILENAME, '/');
    bh_config_load(ini_path, &g_cfg);

    if (!g_cfg.enabled) {
        bh_log("mods off: %s enabled=false", BH_CONFIG_FILENAME);
        g_in_init = 0;
        return;
    }

    if (!g_cfg.target_assembly[0]) {
        bh_log("no target_assembly configured in %s: nothing to load", BH_CONFIG_FILENAME);
        g_in_init = 0;
        return;
    }

    bh_join_path(g_target_path, sizeof(g_target_path), g_game_dir, g_cfg.target_assembly, '/');
    if (!posix_path_exists(g_target_path)) {
        bh_log("no target %s: nothing to load", g_target_path);
        g_in_init = 0;
        return;
    }

    snprintf(g_target_dir, sizeof(g_target_dir), "%s", g_target_path);
    char *slash = strrchr(g_target_dir, '/');
    if (slash) {
        *slash = '\0';
        snprintf(g_target_asm, sizeof(g_target_asm), "%s", slash + 1);
        char *dot = strrchr(g_target_asm, '.');
        if (dot) {
            *dot = '\0';
        }
    }

    g_active = 1;
    bh_log("posix active: game=%s target=%s lib=%s", g_game_dir, g_target_path, g_target_dir);
    g_in_init = 0;
}

static void populate_mono_api(void *handle)
{
    void *lookup = handle ? handle : RTLD_NEXT;
    if (!g_mono_api.jit_init_version) {
        g_mono_api.jit_init_version = (bh_mono_jit_init_version_fn)bh_next_sym(lookup, "mono_jit_init_version");
    }
    if (!g_mono_api.jit_parse_options) {
        g_mono_api.jit_parse_options = (bh_mono_jit_parse_options_fn)bh_next_sym(lookup, "mono_jit_parse_options");
    }
    if (!g_mono_api.debug_init) {
        g_mono_api.debug_init = (bh_mono_debug_init_fn)bh_next_sym(lookup, "mono_debug_init");
    }
    if (!g_mono_api.thread_current) {
        g_mono_api.thread_current = (bh_mono_thread_current_fn)bh_next_sym(lookup, "mono_thread_current");
    }
    if (!g_mono_api.thread_set_main) {
        g_mono_api.thread_set_main = (bh_mono_thread_set_main_fn)bh_next_sym(lookup, "mono_thread_set_main");
    }
    if (!g_mono_api.domain_set_config) {
        g_mono_api.domain_set_config = (bh_mono_domain_set_config_fn)bh_next_sym(lookup, "mono_domain_set_config");
    }
    if (!g_mono_api.config_parse) {
        g_mono_api.config_parse = (bh_mono_config_parse_fn)bh_next_sym(lookup, "mono_config_parse");
    }
    if (!g_mono_api.domain_assembly_open) {
        g_mono_api.domain_assembly_open = (bh_mono_domain_assembly_open_fn)bh_next_sym(lookup, "mono_domain_assembly_open");
    }
    if (!g_mono_api.assembly_get_image) {
        g_mono_api.assembly_get_image = (bh_mono_assembly_get_image_fn)bh_next_sym(lookup, "mono_assembly_get_image");
    }
    if (!g_mono_api.class_from_name) {
        g_mono_api.class_from_name = (bh_mono_class_from_name_fn)bh_next_sym(lookup, "mono_class_from_name");
    }
    if (!g_mono_api.class_get_method_from_name) {
        g_mono_api.class_get_method_from_name = (bh_mono_class_get_method_from_name_fn)bh_next_sym(lookup, "mono_class_get_method_from_name");
    }
    if (!g_mono_api.runtime_invoke) {
        g_mono_api.runtime_invoke = (bh_mono_runtime_invoke_fn)bh_next_sym(lookup, "mono_runtime_invoke");
    }
    if (!g_mono_api.object_to_string) {
        g_mono_api.object_to_string = (bh_mono_object_to_string_fn)bh_next_sym(lookup, "mono_object_to_string");
    }
    if (!g_mono_api.string_to_utf8) {
        g_mono_api.string_to_utf8 = (bh_mono_string_to_utf8_fn)bh_next_sym(lookup, "mono_string_to_utf8");
    }
    if (!g_mono_api.mono_free) {
        g_mono_api.mono_free = (bh_mono_free_fn)bh_next_sym(lookup, "mono_free");
    }
}

static void bh_hooked_mono_set_assemblies_path(const char *path)
{
    bh_posix_init();
    if (!g_mono_api.set_assemblies_path) {
        g_mono_api.set_assemblies_path = (bh_mono_set_assemblies_path_fn)bh_next_sym(RTLD_NEXT, "mono_set_assemblies_path");
    }
    if (!g_mono_api.set_assemblies_path) {
        return;
    }
    if (g_active) {
        char *combined = bh_mono_rewrite_assemblies_path(path, g_target_dir, ':');
        if (combined) {
            bh_log("posix mono_set_assemblies_path: lib=%s", g_target_dir);
            g_mono_api.set_assemblies_path(combined);
            free(combined);
            return;
        }
    }
    g_mono_api.set_assemblies_path(path);
}

static void bh_hooked_mono_set_assemblies_path_null_sep(const char *path)
{
    bh_posix_init();
    if (!g_mono_api.set_assemblies_path_null_sep) {
        g_mono_api.set_assemblies_path_null_sep = (bh_mono_set_assemblies_path_null_sep_fn)bh_next_sym(RTLD_NEXT, "mono_set_assemblies_path_null_separated");
    }
    if (!g_mono_api.set_assemblies_path_null_sep) {
        return;
    }
    if (g_active) {
        char *combined = bh_mono_rewrite_assemblies_path_null_sep(path, g_target_dir, ':');
        if (combined) {
            bh_log("posix mono_set_assemblies_path_null_separated: lib=%s", g_target_dir);
            g_mono_api.set_assemblies_path_null_sep(combined);
            free(combined);
            return;
        }
    }
    g_mono_api.set_assemblies_path_null_sep(path);
}

static bh_mono_domain *bh_hooked_mono_jit_init_version(const char *root_domain_name, const char *runtime_version)
{
    bh_posix_init();
    populate_mono_api(RTLD_NEXT);
    if (!g_active) {
        return g_mono_api.jit_init_version ? g_mono_api.jit_init_version(root_domain_name, runtime_version) : NULL;
    }
    return bh_mono_on_jit_init(&g_mono_api, &g_cfg, g_target_path, g_exe_path, root_domain_name, runtime_version);
}

static int bh_hooked_coreclr_initialize(
    const char *exe_path,
    const char *app_domain_friendly_name,
    int property_count,
    const char **property_keys,
    const char **property_values,
    void **host_handle,
    unsigned int *domain_id
)
{
    bh_posix_init();
    if (!g_real_coreclr_init) {
        g_real_coreclr_init = (bh_coreclr_initialize_fn)bh_next_sym(RTLD_NEXT, "coreclr_initialize");
    }
    if (!g_real_coreclr_create_delegate) {
        g_real_coreclr_create_delegate = (bh_coreclr_create_delegate_fn)bh_next_sym(RTLD_NEXT, "coreclr_create_delegate");
    }
    if (!g_real_coreclr_init) {
        return -1;
    }
    if (!g_active) {
        return g_real_coreclr_init(exe_path, app_domain_friendly_name, property_count, property_keys, property_values, host_handle, domain_id);
    }

    const char **v2 = property_count > 0 && property_keys && property_values
        ? (const char **)malloc(sizeof(char *) * (size_t)property_count) : NULL;
    if (!v2) {
        int found_app_paths = 0;
        int found_tpa = 0;
        bh_log("posix coreclr_initialize: APP_PATHS and TRUSTED_PLATFORM_ASSEMBLIES rewrites skipped (no properties, invalid arrays, or allocation failed)");
        for (int i = 0; property_keys && property_values && i < property_count; i++) {
            if (property_keys[i] && strcmp(property_keys[i], "APP_PATHS") == 0) {
                found_app_paths = 1;
                bh_log("posix coreclr_initialize APP_PATHS: original=[%s] effective=[%s]", property_values[i] ? property_values[i] : "(null)", property_values[i] ? property_values[i] : "(null)");
            } else if (property_keys[i] && strcmp(property_keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
                found_tpa = 1;
                bh_log("posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[%s] effective=[%s]", property_values[i] ? property_values[i] : "(null)", property_values[i] ? property_values[i] : "(null)");
            }
        }
        if (!found_app_paths) {
            bh_log("posix coreclr_initialize APP_PATHS: original=(absent) effective=(absent)");
        }
        if (!found_tpa) {
            bh_log("posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=(absent) effective=(absent)");
        }
        return g_real_coreclr_init(exe_path, app_domain_friendly_name, property_count, property_keys, property_values, host_handle, domain_id);
    }

    char *alloc_app_paths = NULL;
    char *alloc_tpa = NULL;
    int found_app_paths = 0;
    int found_tpa = 0;
    for (int i = 0; i < property_count; i++) {
        v2[i] = property_values[i];
        if (property_keys[i] && strcmp(property_keys[i], "APP_PATHS") == 0) {
            found_app_paths = 1;
            alloc_app_paths = (char *)calloc(1, 1);
            if (alloc_app_paths) {
                v2[i] = alloc_app_paths;
            }
            bh_log("posix coreclr_initialize APP_PATHS: original=[%s] effective=[%s]", property_values[i] ? property_values[i] : "(null)", v2[i] ? v2[i] : "(null)");
        } else if (property_keys[i] && strcmp(property_keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
            found_tpa = 1;
            if (!alloc_tpa) {
                alloc_tpa = bh_coreclr_build_tpa(
                    property_values[i],
                    g_cfg.coreclr_tpa_allowlist,
                    g_target_path,
                    '/',
                    ':',
                    BH_CASE_INSENSITIVE_PATHS
                );
                if (alloc_tpa) {
                    v2[i] = alloc_tpa;
                }
            } else {
                bh_log("posix coreclr_initialize: duplicate TRUSTED_PLATFORM_ASSEMBLIES; preserving original");
            }
            bh_log("posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[%s] effective=[%s]", property_values[i] ? property_values[i] : "(null)", v2[i] ? v2[i] : "(null)");
        }
    }
    if (!found_app_paths) {
        bh_log("posix coreclr_initialize APP_PATHS: original=(absent) effective=(absent)");
    }
    if (!found_tpa) {
        bh_log("posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=(absent) effective=(absent)");
    }

    int rc = g_real_coreclr_init(exe_path, app_domain_friendly_name, property_count, property_keys, v2, host_handle, domain_id);
    free(alloc_app_paths);
    free(alloc_tpa);
    free((void *)v2);

    bh_log("posix coreclr_initialize rc=0x%08x", rc);
    if (rc >= 0 && g_real_coreclr_create_delegate) {
        void (*start)(void) = NULL;
        int rc2 = g_real_coreclr_create_delegate(
            *host_handle,
            *domain_id,
            g_target_asm,
            BH_ENTRYPOINT_TYPE,
            BH_ENTRYPOINT_METHOD,
            (void **)&start
        );
        bh_log("posix %s %s: create_delegate rc=0x%08x", g_target_asm, BH_ENTRYPOINT_FULL_NAME, rc2);
        if (rc2 >= 0 && start) {
            start();
            bh_log("posix coreclr: entry point returned");
        }
    }
    return rc;
}

static void *bh_dlsym_impl(void *handle, const char *symbol)
{
    void *real_ptr = bh_next_sym(handle, symbol);
    if (!symbol || !real_ptr) {
        return real_ptr;
    }

    bh_posix_init();
    if (!g_active) {
        return real_ptr;
    }

    if (strcmp(symbol, "mono_set_assemblies_path") == 0) {
        g_mono_api.set_assemblies_path = (bh_mono_set_assemblies_path_fn)real_ptr;
        bh_log("posix dlsym: wrapped mono_set_assemblies_path");
        return (void *)bh_hooked_mono_set_assemblies_path;
    }

    if (strcmp(symbol, "mono_set_assemblies_path_null_separated") == 0) {
        g_mono_api.set_assemblies_path_null_sep = (bh_mono_set_assemblies_path_null_sep_fn)real_ptr;
        bh_log("posix dlsym: wrapped mono_set_assemblies_path_null_separated");
        return (void *)bh_hooked_mono_set_assemblies_path_null_sep;
    }

    if (strcmp(symbol, "mono_jit_init_version") == 0) {
        g_mono_api.jit_init_version = (bh_mono_jit_init_version_fn)real_ptr;
        populate_mono_api(handle);
        bh_log("posix dlsym: wrapped mono_jit_init_version");
        return (void *)bh_hooked_mono_jit_init_version;
    }

    if (strcmp(symbol, "coreclr_initialize") == 0) {
        g_real_coreclr_init = (bh_coreclr_initialize_fn)real_ptr;
        g_real_coreclr_create_delegate = (bh_coreclr_create_delegate_fn)bh_next_sym(handle ? handle : RTLD_NEXT, "coreclr_create_delegate");
        bh_log("posix dlsym: wrapped coreclr_initialize");
        return (void *)bh_hooked_coreclr_initialize;
    }

    return real_ptr;
}

#ifdef __APPLE__
static void *bh_dlsym(void *handle, const char *symbol)
{
    return bh_dlsym_impl(handle, symbol);
}

BH_DYLD_INTERPOSE(bh_dlsym, dlsym)
#elif defined(__linux__)
void *dlsym(void *handle, const char *symbol)
{
    return bh_dlsym_impl(handle, symbol);
}

#endif

/* Direct-export fallback wrappers for targets linked without dlsym. */
void mono_set_assemblies_path(const char *path)
{
    bh_hooked_mono_set_assemblies_path(path);
}

void mono_set_assemblies_path_null_separated(const char *path)
{
    bh_hooked_mono_set_assemblies_path_null_sep(path);
}

bh_mono_domain *mono_jit_init_version(const char *root_domain_name, const char *runtime_version)
{
    return bh_hooked_mono_jit_init_version(root_domain_name, runtime_version);
}

int coreclr_initialize(
    const char *exe_path,
    const char *app_domain_friendly_name,
    int property_count,
    const char **property_keys,
    const char **property_values,
    void **host_handle,
    unsigned int *domain_id
)
{
    return bh_hooked_coreclr_initialize(exe_path, app_domain_friendly_name, property_count, property_keys, property_values, host_handle, domain_id);
}
