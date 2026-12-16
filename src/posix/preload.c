#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "../config.h"
#include "../coreclr_hook.h"
#include "../log.h"
#include "../mono_hook.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
typedef int (*bh_open_fn)(const char *path, int oflag, ...);

static bh_config g_cfg;
static int g_initialized;
static int g_in_init;
static int g_active;
static _Thread_local int g_in_open_hook;

static char g_exe_path[BH_MAX_PATH];
static char g_game_dir[BH_MAX_PATH];
static char g_managed_dir[BH_MAX_PATH];
static size_t g_managed_dir_len;
static char g_target_path[BH_MAX_PATH];
static char g_target_dir[BH_MAX_PATH];
static char g_platform_dir[BH_MAX_PATH];
static char g_target_asm[256];
static char g_unity_version[64];
static bh_effective_paths g_paths;
static int g_search_paths_published;

static bh_mono_api g_mono_api;
static bh_coreclr_initialize_fn g_real_coreclr_init;
static void *g_coreclr_fbase;
static bh_coreclr_create_delegate_fn g_real_coreclr_create_delegate;

#if defined(__linux__)
static bh_dlsym_fn g_real_dlsym;
static bh_open_fn g_real_open;
static bh_open_fn g_real_open64;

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

static int bh_call_real_open(const char *path, int oflag, int has_mode, mode_t mode, int is_64)
{
    if (is_64) {
        if (!g_real_open64) {
            g_real_open64 = (bh_open_fn)bh_next_sym(RTLD_NEXT, "open64");
        }
        if (g_real_open64) {
            return has_mode ? g_real_open64(path, oflag, mode) : g_real_open64(path, oflag);
        }
    }
    if (!g_real_open) {
        g_real_open = (bh_open_fn)bh_next_sym(RTLD_NEXT, "open");
    }
    if (!g_real_open) {
        return -1;
    }
    return has_mode ? g_real_open(path, oflag, mode) : g_real_open(path, oflag);
}
#else
static void *bh_next_sym(void *handle, const char *symbol)
{
    return dlsym(handle, symbol);
}

static int bh_call_real_open(const char *path, int oflag, int has_mode, mode_t mode, int is_64)
{
    (void)is_64;
    return has_mode ? open(path, oflag, mode) : open(path, oflag);
}
#endif

static int posix_path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int posix_dir_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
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

static void trim_trailing_slashes(char *path)
{
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') {
        path[--len] = '\0';
    }
}

static void resolve_mono_override_dir(const char *raw, char *out, size_t out_cap)
{
    bh_join_path(out, out_cap, g_game_dir, raw, '/');
    trim_trailing_slashes(out);
#ifdef __APPLE__
    if (!posix_dir_exists(out)) {
        const char *res_suffix = "/Contents/Resources";
        size_t g_len = strlen(g_game_dir);
        size_t s_len = strlen(res_suffix);
        if (g_len > s_len && strcmp(g_game_dir + g_len - s_len, res_suffix) == 0) {
            /* Strip /<AppName>.app/Contents/Resources so legacy Doorstop #67 paths still resolve. */
            char app_parent[BH_MAX_PATH];
            size_t prefix_len = g_len - s_len;
            snprintf(app_parent, sizeof(app_parent), "%.*s", (int)prefix_len, g_game_dir);
            char *slash = strrchr(app_parent, '/');
            if (slash) {
                *slash = '\0';
                char candidate[BH_MAX_PATH];
                bh_join_path(candidate, sizeof(candidate), app_parent, raw, '/');
                trim_trailing_slashes(candidate);
                if (posix_dir_exists(candidate)) {
                    snprintf(out, out_cap, "%s", candidate);
                }
            }
        }
    }
#endif
}

#ifdef __APPLE__
static int try_macos_framework_dylib(const char *base, size_t prefix_len)
{
    char contents_dir[BH_MAX_PATH];
    char cand[BH_MAX_PATH];
    if (prefix_len >= sizeof(contents_dir)) {
        return 0;
    }
    memcpy(contents_dir, base, prefix_len);
    contents_dir[prefix_len] = '\0';
    bh_join_path(cand, sizeof(cand), contents_dir, "Frameworks/UnityPlayer.dylib", '/');
    return bh_detect_unity_version_file(cand, g_unity_version, sizeof(g_unity_version));
}
#endif

static void detect_posix_unity_version(void)
{
    char cand[BH_MAX_PATH];
    g_unity_version[0] = '\0';

#ifdef __APPLE__
    bh_join_path(cand, sizeof(cand), g_game_dir, "UnityPlayer.dylib", '/');
    if (bh_detect_unity_version_file(cand, g_unity_version, sizeof(g_unity_version))) {
        return;
    }
    const char *res_suffix = "/Contents/Resources";
    size_t g_len = strlen(g_game_dir);
    size_t r_len = strlen(res_suffix);
    if (g_len > r_len && strcmp(g_game_dir + g_len - r_len, res_suffix) == 0
        && try_macos_framework_dylib(g_game_dir, g_len - strlen("/Resources"))) {
        return;
    }
    if (g_exe_path[0]) {
        const char *macos = strstr(g_exe_path, "/Contents/MacOS/");
        if (macos && try_macos_framework_dylib(g_exe_path, (size_t)(macos - g_exe_path) + strlen("/Contents"))) {
            return;
        }
    }
#else
    bh_join_path(cand, sizeof(cand), g_game_dir, "UnityPlayer.so", '/');
    if (bh_detect_unity_version_file(cand, g_unity_version, sizeof(g_unity_version))) {
        return;
    }
    if (g_exe_path[0]) {
        char exe_dir[BH_MAX_PATH];
        snprintf(exe_dir, sizeof(exe_dir), "%s", g_exe_path);
        char *slash = strrchr(exe_dir, '/');
        if (slash) {
            *slash = '\0';
            bh_join_path(cand, sizeof(cand), exe_dir, "UnityPlayer.so", '/');
            if (bh_detect_unity_version_file(cand, g_unity_version, sizeof(g_unity_version))) {
                return;
            }
        }
    }
#endif

    if (g_exe_path[0]) {
        bh_detect_unity_version_file(g_exe_path, g_unity_version, sizeof(g_unity_version));
    }
}

static void resolve_posix_assembly_paths(void)
{
    detect_posix_unity_version();

    bh_resolve_effective_paths(
        &g_cfg,
        g_unity_version,
        g_game_dir,
        g_platform_dir,
        g_target_dir,
        '/',
        ':',
        BH_CASE_INSENSITIVE_PATHS,
        resolve_mono_override_dir,
        &g_paths
    );

    bh_log(
        "posix unity version=%s; assembly override=[%s] fallback=[%s] (src=%s/%s)",
        g_unity_version[0] ? g_unity_version : "(unknown)",
        g_paths.mono_override[0] ? g_paths.mono_override : "(none)",
        g_paths.mono_fallback[0] ? g_paths.mono_fallback : "(none)",
        g_paths.override_from_assembly_paths ? "AssemblyPaths" : "legacy",
        g_paths.fallback_from_assembly_paths ? "AssemblyPaths" : "legacy"
    );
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

    bh_coreclr_resolve_platform_dir(
        g_target_dir,
        g_cfg.coreclr_platform_subdir,
        '/',
        posix_dir_exists,
        g_platform_dir,
        sizeof(g_platform_dir)
    );

    resolve_posix_assembly_paths();

    /* Data/ before BattleTech_Data/: on macOS Data/Managed is the real folder and the one the runtime's TPA and opens name,
     * while BattleTech_Data is a link to Data that mod launch scripts add. Picking the link would override nothing. */
    static const char *const k_managed_candidates[3] = {
        "Managed/",
        "Data/Managed/",
        "BattleTech_Data/Managed/"
    };
    g_managed_dir[0] = '\0';
    for (int i = 0; i < 3; i++) {
        char cand[BH_MAX_PATH];
        bh_join_path(cand, sizeof(cand), g_game_dir, k_managed_candidates[i], '/');
        if (posix_dir_exists(cand)) {
            snprintf(g_managed_dir, sizeof(g_managed_dir), "%s", cand);
            break;
        }
    }
    if (!g_managed_dir[0]) {
        bh_join_path(g_managed_dir, sizeof(g_managed_dir), g_game_dir, "Managed/", '/');
    }
    g_managed_dir_len = strlen(g_managed_dir);

    g_active = 1;
    bh_log("posix active: game=%s target=%s platform=%s managed=%s", g_game_dir, g_target_path, g_platform_dir, g_managed_dir);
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

static void publish_search_paths(
    const char *orig_paths,
    int orig_is_null_sep,
    const char *override_dirs,
    const char *fallback_dirs
)
{
    char buf[BH_MAX_PATH_LIST];
    bh_build_relative_search_paths(
        g_game_dir,
        override_dirs,
        orig_paths,
        orig_is_null_sep,
        fallback_dirs,
        '/',
        ':',
        BH_CASE_INSENSITIVE_PATHS,
        buf,
        sizeof(buf)
    );
    setenv("BH_ASSEMBLY_SEARCH_PATHS", buf, 1);
    g_search_paths_published = 1;
    bh_log("BH_ASSEMBLY_SEARCH_PATHS=%s", buf[0] ? buf : "(none)");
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
        publish_search_paths(path, 0, g_paths.mono_override, g_paths.mono_fallback);
        char *combined = bh_mono_rewrite_assemblies_path(path, g_paths.mono_override, g_paths.mono_fallback, ':');
        if (combined) {
            bh_log(
                "posix mono_set_assemblies_path: override=%s fallback=%s",
                g_paths.mono_override[0] ? g_paths.mono_override : "(none)",
                g_paths.mono_fallback[0] ? g_paths.mono_fallback : "(none)"
            );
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
        publish_search_paths(path, 1, g_paths.mono_override, g_paths.mono_fallback);
        char *combined = bh_mono_rewrite_assemblies_path_null_sep(path, g_paths.mono_override, g_paths.mono_fallback, ':');
        if (combined) {
            bh_log(
                "posix mono_set_assemblies_path_null_separated: override=%s fallback=%s",
                g_paths.mono_override[0] ? g_paths.mono_override : "(none)",
                g_paths.mono_fallback[0] ? g_paths.mono_fallback : "(none)"
            );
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
    if (!g_search_paths_published) {
        publish_search_paths(g_managed_dir, 0, g_paths.mono_override, g_paths.mono_fallback);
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

    const char **v2 = (const char **)malloc(sizeof(char *) * (size_t)property_count);
    if (!v2) {
        return g_real_coreclr_init(exe_path, app_domain_friendly_name, property_count, property_keys, property_values, host_handle, domain_id);
    }

    char *alloc_app_paths = NULL;
    char *alloc_tpa = NULL;
    const char *orig_app_paths = NULL;
    for (int i = 0; i < property_count; i++) {
        v2[i] = property_values[i];
        if (strcmp(property_keys[i], "APP_PATHS") == 0) {
            orig_app_paths = property_values[i];
            alloc_app_paths = bh_coreclr_rewrite_app_paths(
                property_values[i],
                g_paths.coreclr_override,
                g_paths.coreclr_fallback,
                g_target_dir,
                ':',
                BH_CASE_INSENSITIVE_PATHS
            );
            if (alloc_app_paths) {
                v2[i] = alloc_app_paths;
            }
        } else if (strcmp(property_keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
            alloc_tpa = bh_coreclr_rewrite_tpa(
                property_values[i],
                g_managed_dir,
                g_paths.coreclr_override,
                '/',
                ':',
                BH_CASE_INSENSITIVE_PATHS,
                posix_path_exists
            );
            if (alloc_tpa) {
                v2[i] = alloc_tpa;
            }
        }
    }

    publish_search_paths(
        (orig_app_paths && orig_app_paths[0]) ? orig_app_paths : g_managed_dir,
        0,
        g_paths.coreclr_override,
        g_paths.coreclr_fallback
    );

    int rc = g_real_coreclr_init(exe_path, app_domain_friendly_name, property_count, property_keys, v2, host_handle, domain_id);
    free(alloc_app_paths);
    free(alloc_tpa);
    free((void *)v2);

    bh_log("posix coreclr_initialize rc=0x%08x", rc);
    if (rc >= 0 && g_real_coreclr_create_delegate) {
        void (*start)(void) = NULL;
        int rc2 = g_real_coreclr_create_delegate(*host_handle, *domain_id, g_target_asm, "Doorstop.Entrypoint", "Start", (void **)&start);
        bh_log("posix %s Doorstop.Entrypoint.Start: create_delegate rc=0x%08x", g_target_asm, rc2);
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

/*
 * Only coreclr's own opens under Managed/ are redirected, as the Windows IAT hooks on coreclr.dll do.
 * ModTek's preloader must read the original Managed files, and the assemblies it loads during Start
 * already bind to their Managed (TPA) paths. Checking the Managed/ prefix first avoids dladdr() on
 * every non-Managed open in the game.
 */
static int is_managed_path(const char *path)
{
    if (!g_managed_dir_len) {
        return 0;
    }
#if BH_CASE_INSENSITIVE_PATHS
    return strncasecmp(path, g_managed_dir, g_managed_dir_len) == 0;
#else
    return strncmp(path, g_managed_dir, g_managed_dir_len) == 0;
#endif
}

static int is_coreclr_caller(const void *caller)
{
    void *fbase = g_coreclr_fbase;
    if (!fbase) {
        union {
            bh_coreclr_initialize_fn fn;
            void *ptr;
        } init;
        init.fn = g_real_coreclr_init;
        Dl_info runtime;
        if (!init.ptr || !dladdr(init.ptr, &runtime) || !runtime.dli_fbase) {
            return 0;
        }
        fbase = runtime.dli_fbase;
        g_coreclr_fbase = fbase;
    }
    Dl_info from;
    return dladdr(caller, &from) && fbase == from.dli_fbase;
}

static int bh_open_impl(const char *path, int oflag, int has_mode, mode_t mode, int is_64, const void *caller)
{
    const char *target = path;
    char redir[BH_MAX_PATH];

    if (g_active && !g_in_open_hook && path && ((oflag & O_ACCMODE) == O_RDONLY)
        && is_managed_path(path) && is_coreclr_caller(caller)) {
        g_in_open_hook = 1;
        if (bh_coreclr_redirect_managed_path(
                path,
                g_managed_dir,
                g_game_dir,
                '/',
                BH_CASE_INSENSITIVE_PATHS,
                posix_path_exists,
                redir,
                sizeof(redir),
                is_64 ? "open64" : "open"
            )) {
            target = redir;
        }
        g_in_open_hook = 0;
    }

    return bh_call_real_open(target, oflag, has_mode, mode, is_64);
}

static int open_needs_mode(int oflag)
{
    int mask = O_CREAT;
#ifdef O_TMPFILE
    mask |= O_TMPFILE;
#endif
    return (oflag & mask) != 0;
}

#ifdef __APPLE__
static void *bh_dlsym(void *handle, const char *symbol)
{
    return bh_dlsym_impl(handle, symbol);
}

static int bh_open(const char *path, int oflag, ...)
{
    int has_mode = open_needs_mode(oflag);
    mode_t mode = 0;
    if (has_mode) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return bh_open_impl(path, oflag, has_mode, mode, 0, __builtin_return_address(0));
}

/* libcoreclr.dylib imports open$NOCANCEL and never plain open, so this is the hook its opens arrive through. */
extern int bh_libc_open_nocancel(const char *path, int oflag, ...) __asm("_open$NOCANCEL");

static int bh_open_nocancel(const char *path, int oflag, ...)
{
    int has_mode = open_needs_mode(oflag);
    mode_t mode = 0;
    if (has_mode) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return bh_open_impl(path, oflag, has_mode, mode, 0, __builtin_return_address(0));
}

BH_DYLD_INTERPOSE(bh_dlsym, dlsym)
BH_DYLD_INTERPOSE(bh_open, open)
BH_DYLD_INTERPOSE(bh_open_nocancel, bh_libc_open_nocancel)
#elif defined(__linux__)
void *dlsym(void *handle, const char *symbol)
{
    return bh_dlsym_impl(handle, symbol);
}

int open(const char *path, int oflag, ...)
{
    int has_mode = open_needs_mode(oflag);
    mode_t mode = 0;
    if (has_mode) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return bh_open_impl(path, oflag, has_mode, mode, 0, __builtin_return_address(0));
}

int open64(const char *path, int oflag, ...)
{
    int has_mode = open_needs_mode(oflag);
    mode_t mode = 0;
    if (has_mode) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return bh_open_impl(path, oflag, has_mode, mode, 1, __builtin_return_address(0));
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
