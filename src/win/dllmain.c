#include "../config.h"
#include "../coreclr_hook.h"
#include "../log.h"
#include "../mono_hook.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "proxy_names.h"

void *bh_proxy_ptrs[BH_PROXY_COUNT];

static bh_config g_cfg;
static char g_exe_path[BH_MAX_PATH];
static char g_game_dir[BH_MAX_PATH];
static char g_managed_dir[BH_MAX_PATH];
static char g_target_path[BH_MAX_PATH];
static char g_target_dir[BH_MAX_PATH];
static char g_target_asm[256];
static char g_unity_version[64];
static bh_effective_paths g_paths;

static FARPROC (WINAPI *g_real_gpa)(HMODULE, LPCSTR);

/* CoreCLR state */
static bh_coreclr_initialize_fn g_real_coreclr_init;
static bh_coreclr_create_delegate_fn g_real_coreclr_create_delegate;

/* Mono state */
static bh_mono_api g_mono_api;

static char *to_utf8(const WCHAR *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) {
        return NULL;
    }
    char *s = (char *)malloc((size_t)n);
    if (s) {
        WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    }
    return s;
}

static WCHAR *to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) {
        return NULL;
    }
    WCHAR *w = (WCHAR *)malloc(sizeof(WCHAR) * (size_t)n);
    if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    }
    return w;
}

static int path_exists_utf8(const char *path)
{
    WCHAR *w = to_wide(path);
    if (!w) {
        return 0;
    }
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return attr != INVALID_FILE_ATTRIBUTES;
}

static int dir_exists_utf8(const char *path)
{
    WCHAR *w = to_wide(path);
    if (!w) {
        return 0;
    }
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static BOOL iat_hook(HMODULE mod, const char *dll, void *target, void *detour)
{
    if (!mod || !target || !detour) {
        return FALSE;
    }
    BYTE *base = (BYTE *)mod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return FALSE;
    }
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return FALSE;
    }
    IMAGE_DATA_DIRECTORY d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!d.VirtualAddress) {
        return FALSE;
    }
    for (IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + d.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char *)(base + imp->Name), dll) != 0) {
            continue;
        }
        for (IMAGE_THUNK_DATA *t = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk); t->u1.Function; t++) {
            if ((void *)t->u1.Function != target) {
                continue;
            }
            DWORD old_prot = 0;
            if (VirtualProtect(&t->u1.Function, sizeof(void *), PAGE_READWRITE, &old_prot)) {
                t->u1.Function = (ULONG_PTR)detour;
                VirtualProtect(&t->u1.Function, sizeof(void *), old_prot, &old_prot);
                return TRUE;
            }
            return FALSE;
        }
    }
    return FALSE;
}

static int hooked_coreclr_init(
    const char *exe_path,
    const char *name,
    int n,
    const char **keys,
    const char **values,
    void **host,
    unsigned int *domain
)
{
    const char **v2 = n > 0 && keys && values ? (const char **)malloc(sizeof(char *) * (size_t)n) : NULL;
    if (!v2) {
        int found_app_paths = 0;
        int found_tpa = 0;
        bh_log("coreclr_initialize: APP_PATHS and TRUSTED_PLATFORM_ASSEMBLIES rewrites skipped (no properties, invalid arrays, or allocation failed)");
        for (int i = 0; keys && values && i < n; i++) {
            if (keys[i] && strcmp(keys[i], "APP_PATHS") == 0) {
                found_app_paths = 1;
                bh_log("coreclr_initialize APP_PATHS: original=[%s] effective=[%s]", values[i] ? values[i] : "(null)", values[i] ? values[i] : "(null)");
            } else if (keys[i] && strcmp(keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
                found_tpa = 1;
                bh_log("coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[%s] effective=[%s]", values[i] ? values[i] : "(null)", values[i] ? values[i] : "(null)");
            }
        }
        if (!found_app_paths) {
            bh_log("coreclr_initialize APP_PATHS: original=(absent) effective=(absent)");
        }
        if (!found_tpa) {
            bh_log("coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=(absent) effective=(absent)");
        }
        return g_real_coreclr_init(exe_path, name, n, keys, values, host, domain);
    }

    char *alloc_app_paths = NULL;
    char *alloc_tpa = NULL;
    int found_app_paths = 0;
    int found_tpa = 0;

    for (int i = 0; i < n; i++) {
        v2[i] = values[i];
        if (keys[i] && strcmp(keys[i], "APP_PATHS") == 0) {
            found_app_paths = 1;
            alloc_app_paths = bh_coreclr_rewrite_app_paths(
                values[i],
                g_paths.override_paths,
                g_paths.fallback_paths,
                g_target_dir,
                ';',
                1
            );
            if (alloc_app_paths) {
                v2[i] = alloc_app_paths;
            }
            bh_log("coreclr_initialize APP_PATHS: original=[%s] effective=[%s]", values[i] ? values[i] : "(null)", v2[i] ? v2[i] : "(null)");
        } else if (keys[i] && strcmp(keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
            found_tpa = 1;
            if (!alloc_tpa) {
                static const char *const allowlist[] = BH_CORECLR_TPA_ALLOWLIST;
                alloc_tpa = bh_coreclr_filter_tpa(values[i], allowlist, sizeof(allowlist) / sizeof(allowlist[0]), '\\', ';', 1);
                if (alloc_tpa) {
                    v2[i] = alloc_tpa;
                }
            } else {
                bh_log("coreclr_initialize: duplicate TRUSTED_PLATFORM_ASSEMBLIES; preserving original");
            }
            bh_log("coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[%s] effective=[%s]", values[i] ? values[i] : "(null)", v2[i] ? v2[i] : "(null)");
        }
    }
    if (!found_app_paths) {
        bh_log("coreclr_initialize APP_PATHS: original=(absent) effective=(absent)");
    }
    if (!found_tpa) {
        bh_log("coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=(absent) effective=(absent)");
    }

    int rc = g_real_coreclr_init(exe_path, name, n, keys, v2, host, domain);
    free(alloc_app_paths);
    free(alloc_tpa);
    free((void *)v2);

    bh_log("coreclr_initialize rc=0x%08x", rc);
    if (rc >= 0 && g_real_coreclr_create_delegate) {
        void (*start)(void) = NULL;
        int rc2 = g_real_coreclr_create_delegate(
            *host,
            *domain,
            g_target_asm,
            BH_ENTRYPOINT_TYPE,
            BH_ENTRYPOINT_METHOD,
            (void **)&start
        );
        bh_log("%s %s: create_delegate rc=0x%08x", g_target_asm, BH_ENTRYPOINT_FULL_NAME, rc2);
        if (rc2 >= 0 && start) {
            start();
            bh_log("coreclr: entry point returned");
        }
    }
    return rc;
}

static void hooked_mono_set_assemblies_path(const char *path)
{
    char *combined = bh_mono_rewrite_assemblies_path(path, g_paths.override_paths, g_paths.fallback_paths, ';');
    if (combined) {
        bh_log(
            "mono_set_assemblies_path: override=%s fallback=%s",
            g_paths.override_paths[0] ? g_paths.override_paths : "(none)",
            g_paths.fallback_paths[0] ? g_paths.fallback_paths : "(none)"
        );
        g_mono_api.set_assemblies_path(combined);
        free(combined);
        return;
    }
    g_mono_api.set_assemblies_path(path);
}

static void hooked_mono_set_assemblies_path_null_sep(const char *path)
{
    char *combined = bh_mono_rewrite_assemblies_path_null_sep(path, g_paths.override_paths, g_paths.fallback_paths, ';');
    if (combined) {
        bh_log(
            "mono_set_assemblies_path_null_separated: override=%s fallback=%s",
            g_paths.override_paths[0] ? g_paths.override_paths : "(none)",
            g_paths.fallback_paths[0] ? g_paths.fallback_paths : "(none)"
        );
        g_mono_api.set_assemblies_path_null_sep(combined);
        free(combined);
        return;
    }
    g_mono_api.set_assemblies_path_null_sep(path);
}

static bh_mono_domain *hooked_mono_jit_init_version(const char *root_domain_name, const char *runtime_version)
{
    return bh_mono_on_jit_init(&g_mono_api, &g_cfg, g_target_path, g_exe_path, root_domain_name, runtime_version);
}

static FARPROC WINAPI gpa_detour(HMODULE mod, LPCSTR name)
{
    FARPROC p = g_real_gpa(mod, name);
    if (!HIWORD(name) || !p) {
        return p;
    }

    if (strcmp(name, "coreclr_initialize") == 0) {
        g_real_coreclr_init = (bh_coreclr_initialize_fn)p;
        g_real_coreclr_create_delegate = (bh_coreclr_create_delegate_fn)g_real_gpa(mod, "coreclr_create_delegate");
        bh_log("coreclr_initialize wrapped (override=%s fallback=%s)", g_paths.override_paths[0] ? g_paths.override_paths : "(none)", g_paths.fallback_paths[0] ? g_paths.fallback_paths : "(none)");
        return (FARPROC)hooked_coreclr_init;
    }

    if (strcmp(name, "mono_set_assemblies_path") == 0) {
        g_mono_api.set_assemblies_path = (bh_mono_set_assemblies_path_fn)p;
        return (FARPROC)hooked_mono_set_assemblies_path;
    }

    if (strcmp(name, "mono_set_assemblies_path_null_separated") == 0) {
        g_mono_api.set_assemblies_path_null_sep = (bh_mono_set_assemblies_path_null_sep_fn)p;
        return (FARPROC)hooked_mono_set_assemblies_path_null_sep;
    }

    if (strcmp(name, "mono_jit_init_version") == 0) {
        g_mono_api.jit_init_version = (bh_mono_jit_init_version_fn)p;
        g_mono_api.jit_parse_options = (bh_mono_jit_parse_options_fn)g_real_gpa(mod, "mono_jit_parse_options");
        g_mono_api.debug_init = (bh_mono_debug_init_fn)g_real_gpa(mod, "mono_debug_init");
        g_mono_api.thread_current = (bh_mono_thread_current_fn)g_real_gpa(mod, "mono_thread_current");
        g_mono_api.thread_set_main = (bh_mono_thread_set_main_fn)g_real_gpa(mod, "mono_thread_set_main");
        g_mono_api.domain_set_config = (bh_mono_domain_set_config_fn)g_real_gpa(mod, "mono_domain_set_config");
        g_mono_api.config_parse = (bh_mono_config_parse_fn)g_real_gpa(mod, "mono_config_parse");
        g_mono_api.domain_assembly_open = (bh_mono_domain_assembly_open_fn)g_real_gpa(mod, "mono_domain_assembly_open");
        g_mono_api.assembly_get_image = (bh_mono_assembly_get_image_fn)g_real_gpa(mod, "mono_assembly_get_image");
        g_mono_api.class_from_name = (bh_mono_class_from_name_fn)g_real_gpa(mod, "mono_class_from_name");
        g_mono_api.class_get_method_from_name = (bh_mono_class_get_method_from_name_fn)g_real_gpa(mod, "mono_class_get_method_from_name");
        g_mono_api.runtime_invoke = (bh_mono_runtime_invoke_fn)g_real_gpa(mod, "mono_runtime_invoke");
        g_mono_api.object_to_string = (bh_mono_object_to_string_fn)g_real_gpa(mod, "mono_object_to_string");
        g_mono_api.string_to_utf8 = (bh_mono_string_to_utf8_fn)g_real_gpa(mod, "mono_string_to_utf8");
        g_mono_api.mono_free = (bh_mono_free_fn)g_real_gpa(mod, "mono_free");
        bh_log("mono_jit_init_version wrapped");
        return (FARPROC)hooked_mono_jit_init_version;
    }

    return p;
}

static void load_proxy(void)
{
    WCHAR sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    wcscat_s(sys, MAX_PATH, L"\\winhttp.dll");
    HMODULE real = LoadLibraryW(sys);
    int missing = 0;
    for (int i = 0; i < BH_PROXY_COUNT; i++) {
        bh_proxy_ptrs[i] = real ? (void *)GetProcAddress(real, bh_proxy_names[i]) : NULL;
        if (!bh_proxy_ptrs[i]) {
            missing++;
        }
    }
    bh_log("winhttp proxy: %ls %s, %d of %d exports resolved", sys, real ? "loaded" : "NOT LOADED", BH_PROXY_COUNT - missing, BH_PROXY_COUNT);
}

static void compute_target_paths(void)
{
    bh_join_path(g_target_path, sizeof(g_target_path), g_game_dir, g_cfg.target_assembly, '\\');
    snprintf(g_target_dir, sizeof(g_target_dir), "%s", g_target_path);
    char *slash = strrchr(g_target_dir, '\\');
    if (slash) {
        *slash = '\0';
        const char *filename = slash + 1;
        snprintf(g_target_asm, sizeof(g_target_asm), "%s", filename);
        char *dot = strrchr(g_target_asm, '.');
        if (dot) {
            *dot = '\0';
        }
    }
}

static int detect_unity_version_win(const WCHAR *path_w, char *out, size_t out_cap)
{
    if (!path_w || !path_w[0]) {
        return 0;
    }
    FILE *f = _wfopen(path_w, L"rb");
    if (!f) {
        return 0;
    }
    int rc = bh_detect_unity_version_stream(f, out, out_cap);
    fclose(f);
    return rc;
}

static void resolve_win_assembly_paths(HMODULE up, const WCHAR *exe_w)
{
    WCHAR player_w[BH_MAX_PATH];
    int ver_rc = 0;

    if (up && GetModuleFileNameW(up, player_w, BH_MAX_PATH) > 0) {
        ver_rc = detect_unity_version_win(player_w, g_unity_version, sizeof(g_unity_version));
    }
    if (!ver_rc) {
        detect_unity_version_win(exe_w, g_unity_version, sizeof(g_unity_version));
    }

    bh_resolve_effective_paths(
        &g_cfg,
        g_unity_version,
        g_game_dir,
        '\\',
        ';',
        NULL,
        &g_paths
    );

    bh_log(
        "unity version=%s; assembly override=[%s] fallback=[%s] (src=%s/%s)",
        g_unity_version[0] ? g_unity_version : "(unknown)",
        g_paths.override_paths[0] ? g_paths.override_paths : "(none)",
        g_paths.fallback_paths[0] ? g_paths.fallback_paths : "(none)",
        g_paths.override_from_assembly_paths ? "AssemblyPaths" : "none",
        g_paths.fallback_from_assembly_paths ? "AssemblyPaths" : "none"
    );
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) {
        return TRUE;
    }
    DisableThreadLibraryCalls(h);

    WCHAR exe_w[BH_MAX_PATH];
    GetModuleFileNameW(NULL, exe_w, BH_MAX_PATH);
    char *exe_u8 = to_utf8(exe_w);
    if (!exe_u8) {
        load_proxy();
        return TRUE;
    }
    snprintf(g_exe_path, sizeof(g_exe_path), "%s", exe_u8);
    free(exe_u8);

    snprintf(g_game_dir, sizeof(g_game_dir), "%s", g_exe_path);
    char *last_slash = strrchr(g_game_dir, '\\');
    if (last_slash) {
        *last_slash = '\0';
    }

    char log_u8[BH_MAX_PATH];
    bh_join_path(log_u8, sizeof(log_u8), g_game_dir, "battlehinge.log", '\\');
    bh_log_init(log_u8);

    load_proxy();

    char ini_u8[BH_MAX_PATH];
    bh_join_path(ini_u8, sizeof(ini_u8), g_game_dir, BH_CONFIG_FILENAME, '\\');
    bh_config_load(ini_u8, &g_cfg);

    bh_select_managed_dir(
        g_game_dir,
        '\\',
        dir_exists_utf8,
        g_managed_dir,
        sizeof(g_managed_dir)
    );
    if (!g_cfg.enabled) {
        bh_log("mods off: %s enabled=false", BH_CONFIG_FILENAME);
        return TRUE;
    }

    if (!g_cfg.target_assembly[0]) {
        bh_log("no target_assembly configured in %s: nothing to load", BH_CONFIG_FILENAME);
        return TRUE;
    }

    compute_target_paths();
    if (!path_exists_utf8(g_target_path)) {
        bh_log("no target %s: nothing to load", g_target_path);
        return TRUE;
    }

    HMODULE up = GetModuleHandleW(L"UnityPlayer.dll");
    if (!up) {
        bh_log("target %s (%s); UnityPlayer.dll not present in process", g_target_path, g_target_asm);
        return TRUE;
    }

    resolve_win_assembly_paths(up, exe_w);

    g_real_gpa = GetProcAddress;
    BOOL ok = iat_hook(up, "KERNEL32.dll", (void *)GetProcAddress, (void *)gpa_detour);
    bh_log("target %s (%s); UnityPlayer GetProcAddress hook=%d", g_target_path, g_target_asm, ok);
    return TRUE;
}
