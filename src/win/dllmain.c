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
static char g_game_dir[BH_MAX_PATH];
static char g_managed_dir[BH_MAX_PATH];
static WCHAR g_managed_dir_w[BH_MAX_PATH];
static size_t g_managed_dir_wlen;
static char g_target_path[BH_MAX_PATH];
static char g_target_dir[BH_MAX_PATH];
static char g_platform_dir[BH_MAX_PATH];
static char g_target_asm[256];
static char g_unity_version[64];
static char g_mono_override_dirs[BH_MAX_PATH_LIST];
static char g_mono_fallback_dirs[BH_MAX_PATH_LIST];
static char g_coreclr_override_dirs[BH_MAX_PATH_LIST];
static char g_coreclr_fallback_dirs[BH_MAX_PATH_LIST];

static FARPROC (WINAPI *g_real_gpa)(HMODULE, LPCSTR);

/* CoreCLR state */
static bh_coreclr_initialize_fn g_real_coreclr_init;
static bh_coreclr_create_delegate_fn g_real_coreclr_create_delegate;
static HANDLE (WINAPI *g_real_cfw)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static HMODULE (WINAPI *g_real_llexw)(LPCWSTR, HANDLE, DWORD);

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

static LPCWSTR maybe_redirect_managed_w(LPCWSTR path, WCHAR *buf, size_t buf_cap, const char *via)
{
    if (!path || g_managed_dir_wlen == 0 || _wcsnicmp(path, g_managed_dir_w, g_managed_dir_wlen) != 0) {
        return path;
    }
    char *u8 = to_utf8(path);
    if (!u8) {
        return path;
    }
    char redir[BH_MAX_PATH];
    int ok = bh_coreclr_redirect_managed_path(
        u8,
        g_managed_dir,
        g_game_dir,
        '\\',
        1,
        path_exists_utf8,
        redir,
        sizeof(redir),
        via
    );
    free(u8);
    if (!ok) {
        return path;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, redir, -1, buf, (int)buf_cap);
    return n > 0 ? buf : path;
}

static HANDLE WINAPI cfw_detour(
    LPCWSTR path,
    DWORD acc,
    DWORD share,
    LPSECURITY_ATTRIBUTES sa,
    DWORD disp,
    DWORD flags,
    HANDLE tmpl
)
{
    WCHAR cand[BH_MAX_PATH];
    return g_real_cfw(maybe_redirect_managed_w(path, cand, BH_MAX_PATH, "CreateFileW"), acc, share, sa, disp, flags, tmpl);
}

static HMODULE WINAPI llexw_detour(LPCWSTR path, HANDLE file, DWORD flags)
{
    WCHAR cand[BH_MAX_PATH];
    return g_real_llexw(maybe_redirect_managed_w(path, cand, BH_MAX_PATH, "LoadLibraryExW"), file, flags);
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
    const char **v2 = (const char **)malloc(sizeof(char *) * (size_t)n);
    if (!v2) {
        return g_real_coreclr_init(exe_path, name, n, keys, values, host, domain);
    }

    char *alloc_app_paths = NULL;
    char *alloc_tpa = NULL;

    for (int i = 0; i < n; i++) {
        v2[i] = values[i];
        if (strcmp(keys[i], "APP_PATHS") == 0) {
            alloc_app_paths = bh_coreclr_rewrite_app_paths(
                values[i],
                g_coreclr_override_dirs,
                g_coreclr_fallback_dirs,
                g_target_dir,
                ';',
                1
            );
            if (alloc_app_paths) {
                v2[i] = alloc_app_paths;
            }
        } else if (strcmp(keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
            alloc_tpa = bh_coreclr_rewrite_tpa(
                values[i],
                g_managed_dir,
                g_coreclr_override_dirs,
                '\\',
                ';',
                1,
                path_exists_utf8
            );
            if (alloc_tpa) {
                v2[i] = alloc_tpa;
            }
        }
    }

    int rc = g_real_coreclr_init(exe_path, name, n, keys, v2, host, domain);
    free(alloc_app_paths);
    free(alloc_tpa);
    free((void *)v2);

    bh_log("coreclr_initialize rc=0x%08x", rc);
    if (rc >= 0 && g_real_coreclr_create_delegate) {
        void (*start)(void) = NULL;
        int rc2 = g_real_coreclr_create_delegate(*host, *domain, g_target_asm, "Doorstop.Entrypoint", "Start", (void **)&start);
        bh_log("%s Doorstop.Entrypoint.Start: create_delegate rc=0x%08x", g_target_asm, rc2);
        if (rc2 >= 0 && start) {
            start();
            bh_log("coreclr: entry point returned");
        }
    }
    return rc;
}

static void hooked_mono_set_assemblies_path(const char *path)
{
    char *combined = bh_mono_rewrite_assemblies_path(path, g_mono_override_dirs, g_mono_fallback_dirs, ';');
    if (combined) {
        bh_log(
            "mono_set_assemblies_path: override=%s fallback=%s",
            g_mono_override_dirs[0] ? g_mono_override_dirs : "(none)",
            g_mono_fallback_dirs[0] ? g_mono_fallback_dirs : "(none)"
        );
        g_mono_api.set_assemblies_path(combined);
        free(combined);
        return;
    }
    g_mono_api.set_assemblies_path(path);
}

static void hooked_mono_set_assemblies_path_null_sep(const char *path)
{
    char *combined = bh_mono_rewrite_assemblies_path_null_sep(path, g_mono_override_dirs, g_mono_fallback_dirs, ';');
    if (combined) {
        bh_log(
            "mono_set_assemblies_path_null_separated: override=%s fallback=%s",
            g_mono_override_dirs[0] ? g_mono_override_dirs : "(none)",
            g_mono_fallback_dirs[0] ? g_mono_fallback_dirs : "(none)"
        );
        g_mono_api.set_assemblies_path_null_sep(combined);
        free(combined);
        return;
    }
    g_mono_api.set_assemblies_path_null_sep(path);
}

static bh_mono_domain *hooked_mono_jit_init_version(const char *root_domain_name, const char *runtime_version)
{
    return bh_mono_on_jit_init(&g_mono_api, &g_cfg, g_target_path, root_domain_name, runtime_version);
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
        g_real_cfw = CreateFileW;
        g_real_llexw = LoadLibraryExW;
        BOOL fh = iat_hook(mod, "KERNEL32.dll", (void *)CreateFileW, (void *)cfw_detour);
        BOOL lh = iat_hook(mod, "KERNEL32.dll", (void *)LoadLibraryExW, (void *)llexw_detour);
        bh_log("coreclr_initialize wrapped (override=%s fallback=%s); coreclr hooks CreateFileW=%d LoadLibraryExW=%d", g_coreclr_override_dirs[0] ? g_coreclr_override_dirs : "(none)", g_coreclr_fallback_dirs[0] ? g_coreclr_fallback_dirs : "(none)", fh, lh);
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
    bh_coreclr_resolve_platform_dir(
        g_target_dir,
        g_cfg.coreclr_platform_subdir,
        '\\',
        dir_exists_utf8,
        g_platform_dir,
        sizeof(g_platform_dir)
    );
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

static void resolve_win_assembly_paths(HMODULE up, const WCHAR *exe_w, const WCHAR *exe_dir_w)
{
    WCHAR player_w[BH_MAX_PATH];
    int ver_rc = 0;

    if (up && GetModuleFileNameW(up, player_w, BH_MAX_PATH) > 0) {
        ver_rc = detect_unity_version_win(player_w, g_unity_version, sizeof(g_unity_version));
    }
    if (!ver_rc && exe_dir_w && exe_dir_w[0]) {
        _snwprintf(player_w, BH_MAX_PATH, L"%ls\\UnityPlayer.dll", exe_dir_w);
        player_w[BH_MAX_PATH - 1] = L'\0';
        ver_rc = detect_unity_version_win(player_w, g_unity_version, sizeof(g_unity_version));
    }
    if (!ver_rc) {
        ver_rc = detect_unity_version_win(exe_w, g_unity_version, sizeof(g_unity_version));
    }

    char raw_ovr[BH_MAX_PATH_LIST];
    char raw_fb[BH_MAX_PATH_LIST];
    int has_ovr = bh_config_resolve_assembly_paths(&g_cfg, g_unity_version, "override", raw_ovr, sizeof(raw_ovr));
    int has_fb = bh_config_resolve_assembly_paths(&g_cfg, g_unity_version, "fallback", raw_fb, sizeof(raw_fb));

    if (has_ovr) {
        bh_resolve_path_list(raw_ovr, g_game_dir, '\\', ';', NULL, g_mono_override_dirs, sizeof(g_mono_override_dirs));
        snprintf(g_coreclr_override_dirs, sizeof(g_coreclr_override_dirs), "%s", g_mono_override_dirs);
    } else {
        bh_resolve_path_list(g_cfg.mono_dll_search_path, g_game_dir, '\\', ';', NULL, g_mono_override_dirs, sizeof(g_mono_override_dirs));
        if (g_platform_dir[0] && g_target_dir[0] && bh_strcasecmp(g_platform_dir, g_target_dir) != 0) {
            snprintf(g_coreclr_override_dirs, sizeof(g_coreclr_override_dirs), "%s;%s", g_platform_dir, g_target_dir);
        } else if (g_platform_dir[0]) {
            snprintf(g_coreclr_override_dirs, sizeof(g_coreclr_override_dirs), "%s", g_platform_dir);
        } else if (g_target_dir[0]) {
            snprintf(g_coreclr_override_dirs, sizeof(g_coreclr_override_dirs), "%s", g_target_dir);
        } else {
            g_coreclr_override_dirs[0] = '\0';
        }
    }

    if (has_fb) {
        bh_resolve_path_list(raw_fb, g_game_dir, '\\', ';', NULL, g_mono_fallback_dirs, sizeof(g_mono_fallback_dirs));
        snprintf(g_coreclr_fallback_dirs, sizeof(g_coreclr_fallback_dirs), "%s", g_mono_fallback_dirs);
    } else {
        bh_resolve_path_list(g_cfg.mono_dll_search_path_fallback, g_game_dir, '\\', ';', NULL, g_mono_fallback_dirs, sizeof(g_mono_fallback_dirs));
        g_coreclr_fallback_dirs[0] = '\0';
    }

    bh_log(
        "unity version=%s; assembly override=[%s] fallback=[%s] (src=%s/%s)",
        g_unity_version[0] ? g_unity_version : "(unknown)",
        g_mono_override_dirs[0] ? g_mono_override_dirs : "(none)",
        g_mono_fallback_dirs[0] ? g_mono_fallback_dirs : "(none)",
        has_ovr ? "AssemblyPaths" : "legacy",
        has_fb ? "AssemblyPaths" : "legacy"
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
    WCHAR exe_dir_w[BH_MAX_PATH];
    wcscpy_s(exe_dir_w, BH_MAX_PATH, exe_w);
    WCHAR *last_slash = wcsrchr(exe_dir_w, L'\\');
    if (last_slash) {
        *last_slash = 0;
    }

    char *game_u8 = to_utf8(exe_dir_w);
    if (!game_u8) {
        load_proxy();
        return TRUE;
    }
    snprintf(g_game_dir, sizeof(g_game_dir), "%s", game_u8);
    free(game_u8);

    char log_u8[BH_MAX_PATH];
    bh_join_path(log_u8, sizeof(log_u8), g_game_dir, "battlehinge.log", '\\');
    bh_log_init(log_u8);

    load_proxy();

    char ini_u8[BH_MAX_PATH];
    bh_join_path(ini_u8, sizeof(ini_u8), g_game_dir, "doorstop_config.ini", '\\');
    bh_config_load(ini_u8, &g_cfg);
    bh_config_apply_env(&g_cfg);

    bh_join_path(g_managed_dir, sizeof(g_managed_dir), g_game_dir, "Managed\\", '\\');
    if (!dir_exists_utf8(g_managed_dir)) {
        char bt_managed[BH_MAX_PATH];
        bh_join_path(bt_managed, sizeof(bt_managed), g_game_dir, "BattleTech_Data\\Managed\\", '\\');
        if (dir_exists_utf8(bt_managed)) {
            snprintf(g_managed_dir, sizeof(g_managed_dir), "%s", bt_managed);
        }
    }
    MultiByteToWideChar(CP_UTF8, 0, g_managed_dir, -1, g_managed_dir_w, BH_MAX_PATH);
    g_managed_dir_wlen = wcslen(g_managed_dir_w);

    if (!g_cfg.enabled) {
        bh_log("mods off: doorstop_config.ini enabled=false");
        return TRUE;
    }

    compute_target_paths();
    if (!path_exists_utf8(g_target_path)) {
        bh_log("no target %s: nothing to load", g_target_path);
        return TRUE;
    }

    HMODULE up = GetModuleHandleW(L"UnityPlayer.dll");
    resolve_win_assembly_paths(up, exe_w, exe_dir_w);
    if (!up) {
        bh_log("target %s (%s); UnityPlayer.dll not present in process", g_target_path, g_target_asm);
        return TRUE;
    }

    g_real_gpa = GetProcAddress;
    BOOL ok = iat_hook(up, "KERNEL32.dll", (void *)GetProcAddress, (void *)gpa_detour);
    bh_log("target %s (%s); UnityPlayer GetProcAddress hook=%d", g_target_path, g_target_asm, ok);
    return TRUE;
}
