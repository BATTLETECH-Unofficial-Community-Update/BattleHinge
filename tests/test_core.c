#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "../src/config.h"
#include "../src/coreclr_hook.h"
#include "../src/log.h"
#include "../src/mono_hook.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;

static void check(const char *name, int cond)
{
    printf("%s\t%s\n", cond ? "PASS" : "FAIL", name);
    if (!cond) {
        g_failures++;
    }
}

/* Mock filesystem table for deterministic path-rewriting tests */
static const char *g_mock_paths[16];
static int g_mock_count;

static void reset_mock_paths(void)
{
    g_mock_count = 0;
}

static void add_mock_path(const char *p)
{
    if (g_mock_count < 16) {
        g_mock_paths[g_mock_count++] = p;
    }
}

static int mock_exists(const char *p)
{
    for (int i = 0; i < g_mock_count; i++) {
        if (bh_strcasecmp(g_mock_paths[i], p) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Mock Mono API */
static int g_mono_parse_called;
static int g_mono_debug_called;
static int g_mono_jit_called;
static int g_mono_thread_main_called;
static int g_mono_domain_cfg_called;
static int g_mono_config_called;
static int g_mono_init_order_ok;
static int g_mono_invoke_called;
static char g_mono_last_opt[256];
static char g_mono_last_asm[256];
static char g_mono_last_base_dir[256];
static char g_mono_last_cfg_file[256];
static char g_mono_domain_buf[16];
static char g_mono_thread_buf[16];
static char g_mono_asm_buf[16];
static char g_mono_img_buf[16];
static char g_mono_class_buf[16];
static char g_mono_method_buf[16];

static void mock_jit_parse_options(int argc, char *argv[])
{
    g_mono_parse_called++;
    if (argc > 0 && argv && argv[0]) {
        snprintf(g_mono_last_opt, sizeof(g_mono_last_opt), "%s", argv[0]);
    }
}

static void mock_debug_init(int fmt)
{
    g_mono_debug_called += fmt;
}

static bh_mono_domain *mock_jit_init_version(const char *name, const char *ver)
{
    (void)name;
    (void)ver;
    g_mono_jit_called++;
    return g_mono_domain_buf;
}

static bh_mono_thread *mock_thread_current(void)
{
    return g_mono_thread_buf;
}

static void mock_thread_set_main(bh_mono_thread *t)
{
    if (t == g_mono_thread_buf && g_mono_jit_called == 1 && g_mono_domain_cfg_called == 0 && g_mono_config_called == 0) {
        g_mono_thread_main_called++;
    }
}

static void mock_domain_set_config(bh_mono_domain *dom, const char *base_dir, const char *config_file)
{
    if (dom == g_mono_domain_buf && g_mono_thread_main_called == 1 && g_mono_config_called == 0) {
        g_mono_domain_cfg_called++;
        snprintf(g_mono_last_base_dir, sizeof(g_mono_last_base_dir), "%s", base_dir ? base_dir : "");
        snprintf(g_mono_last_cfg_file, sizeof(g_mono_last_cfg_file), "%s", config_file ? config_file : "");
    }
}

static bh_mono_assembly *mock_domain_assembly_open(bh_mono_domain *dom, const char *path)
{
    (void)dom;
    g_mono_init_order_ok = (g_mono_thread_main_called == 1 && g_mono_domain_cfg_called == 1 && g_mono_config_called == 1);
    snprintf(g_mono_last_asm, sizeof(g_mono_last_asm), "%s", path);
    return g_mono_asm_buf;
}

static void mock_config_parse(const char *filename)
{
    if (!filename && g_mono_domain_cfg_called == 1) {
        g_mono_config_called++;
    }
}

static bh_mono_image *mock_assembly_get_image(bh_mono_assembly *a)
{
    (void)a;
    return g_mono_img_buf;
}

static bh_mono_class *mock_class_from_name(bh_mono_image *img, const char *ns, const char *name)
{
    (void)img;
    if (strcmp(ns, "Doorstop") == 0 && strcmp(name, "Entrypoint") == 0) {
        return g_mono_class_buf;
    }
    return NULL;
}

static bh_mono_method *mock_class_get_method_from_name(bh_mono_class *k, const char *name, int argc)
{
    (void)k;
    if (strcmp(name, "Start") == 0 && argc == 0) {
        return g_mono_method_buf;
    }
    return NULL;
}

static bh_mono_object *mock_runtime_invoke(bh_mono_method *m, void *obj, void **params, bh_mono_object **exc)
{
    (void)m;
    (void)obj;
    (void)params;
    if (exc) {
        *exc = NULL;
    }
    g_mono_invoke_called++;
    return NULL;
}

int main(void)
{
    const char *tmp_ini = "bh_test_doorstop.ini";
    const char *tmp_bin = "bh_test_player.bin";
    const char *tmp_log = "bh_test.log";
    bh_log_init(tmp_log);

    /* 1. INI parsing (UTF-8 BOM + CRLF + comments + [AssemblyPaths]) */
    FILE *f = fopen(tmp_ini, "wb");
    if (f) {
        const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        fwrite(bom, 1, 3, f);
        fprintf(f, "[General]\r\nenabled=true\r\ntarget_assembly=Mods\\ModTek\\lib\\ModTek.Preloader.dll\r\n");
        fprintf(f, "[AssemblyPaths]\r\n");
        fprintf(f, "# per-version overrides\r\n");
        fprintf(f, "2018.override = Mods/ModTek/lib/u2018, Mods/ModTek/lib\r\n");
        fprintf(f, "2018.fallback = Mods/ModTek/lib/u2018/fallback\r\n");
        fprintf(f, "2018.4.override = Mods/ModTek/lib/2018.4, Mods/ModTek/lib\r\n");
        fprintf(f, "2018.4.2f1.override = Mods/ModTek/lib/2018.4.2f1, Mods/ModTek/lib/2018, Mods/ModTek/lib\r\n");
        fprintf(f, "6000.override = Mods/ModTek/lib/u6, Mods/ModTek/lib\r\n");
        fprintf(f, "6000.fallback =\r\n");
        fprintf(f, "7000.override = Mods/ModTek/lib/u7, Mods/ModTek/lib\r\n");
        fprintf(f, "7000.fallback =\r\n");
        fprintf(f, "# comment\r\n[UnityMono]\r\ndll_search_path_override=Mods\\ModTek\\lib\\mono472\\\r\ndll_search_path_fallback=Mods\\ModTek\\lib\\mono472\\facades\\\r\n");
        fprintf(f, "debug_enabled=true\r\ndebug_address=127.0.0.1:55559\r\ndebug_suspend=false\r\n");
        fprintf(f, "[CoreCLR]\r\nplatform_lib_dir=coreclr10\r\n");
        fclose(f);
    }

    bh_config cfg;
    check("config-load-ok", bh_config_load(tmp_ini, &cfg) == 1);
    check("config-enabled-true", cfg.enabled == 1);
    check("config-target", strcmp(cfg.target_assembly, "Mods\\ModTek\\lib\\ModTek.Preloader.dll") == 0);
    check("config-mono-search", strcmp(cfg.mono_dll_search_path, "Mods\\ModTek\\lib\\mono472\\") == 0);
    check("config-mono-fallback", strcmp(cfg.mono_dll_search_path_fallback, "Mods\\ModTek\\lib\\mono472\\facades\\") == 0);
    check("config-mono-debug-on", cfg.mono_debug_enabled == 1);
    check("config-mono-debug-addr", strcmp(cfg.mono_debug_address, "127.0.0.1:55559") == 0);
    check("config-mono-debug-suspend", cfg.mono_debug_suspend == 0);
    check("config-coreclr-subdir", strcmp(cfg.coreclr_platform_subdir, "coreclr10") == 0);
    check("config-assembly-rule-count", cfg.assembly_path_rule_count == 8);

    bh_config missing_cfg;
    check("config-missing-defaults", bh_config_load("does_not_exist_bh.ini", &missing_cfg) == 0 && missing_cfg.enabled == 1);

    /* 1b. AssemblyPaths specificity resolution */
    char ap_val[BH_MAX_PATH_LIST];
    check(
        "assembly-paths-patch-override",
        bh_config_resolve_assembly_paths(&cfg, "2018.4.2f1", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib/2018.4.2f1, Mods/ModTek/lib/2018, Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-patch-fallback-inherits-major",
        bh_config_resolve_assembly_paths(&cfg, "2018.4.2f1", "fallback", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib/u2018/fallback") == 0
    );
    check(
        "assembly-paths-minor-override",
        bh_config_resolve_assembly_paths(&cfg, "2018.4.9f1", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib/2018.4, Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-major-override",
        bh_config_resolve_assembly_paths(&cfg, "2018.3.14f1", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib/u2018, Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-empty-fallback-present",
        bh_config_resolve_assembly_paths(&cfg, "6000.6.12f1", "fallback", ap_val, sizeof(ap_val)) == 1
        && ap_val[0] == '\0'
    );
    check(
        "assembly-paths-unknown-version",
        bh_config_resolve_assembly_paths(&cfg, "9999.0.0f1", "override", ap_val, sizeof(ap_val)) == 0
    );

    /* Unversioned defaults and per-mode precedence. */
    f = fopen(tmp_ini, "wb");
    if (f) {
        fprintf(f, "[AssemblyPaths]\nOVERRIDE=old\noverride=Mods/ModTek/lib\n");
        fprintf(f, "2018.fallback=Mods/ModTek/lib/u2018/facade/\n");
        fprintf(f, "2019.override=version-specific\n7000.override=\n");
        fprintf(f, "[UnityMono]\ndll_search_path_override=legacy\ndll_search_path_fallback=legacy-fallback\n");
        fclose(f);
    }
    bh_config defaults_cfg;
    check("assembly-paths-default-config-load", bh_config_load(tmp_ini, &defaults_cfg) == 1);
    check("assembly-paths-default-case-and-duplicate", defaults_cfg.assembly_path_rule_count == 4);
    check(
        "assembly-paths-default-override",
        bh_config_resolve_assembly_paths(&defaults_cfg, "2018.4.2f1", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-versioned-fallback-with-default-override",
        bh_config_resolve_assembly_paths(&defaults_cfg, "2018.4.2f1", "fallback", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib/u2018/facade/") == 0
    );
    check(
        "assembly-paths-default-unknown-version",
        bh_config_resolve_assembly_paths(&defaults_cfg, "9999.0.0f1", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-default-null-version",
        bh_config_resolve_assembly_paths(&defaults_cfg, NULL, "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-default-empty-version",
        bh_config_resolve_assembly_paths(&defaults_cfg, "", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "Mods/ModTek/lib") == 0
    );
    check(
        "assembly-paths-versioned-override-wins",
        bh_config_resolve_assembly_paths(&defaults_cfg, "2019.4.0f1", "override", ap_val, sizeof(ap_val)) == 1
        && strcmp(ap_val, "version-specific") == 0
    );
    check(
        "assembly-paths-versioned-empty-disables-default",
        bh_config_resolve_assembly_paths(&defaults_cfg, "7000.0.0a1", "override", ap_val, sizeof(ap_val)) == 1
        && ap_val[0] == '\0'
    );
    check(
        "assembly-paths-no-default-for-other-mode",
        bh_config_resolve_assembly_paths(&defaults_cfg, "6000.0.0f1", "fallback", ap_val, sizeof(ap_val)) == 0
    );

    bh_effective_paths effective;
    bh_resolve_effective_paths(&defaults_cfg, "2018.4.2f1", "/game", "/platform", "/target", '/', ':', 0, NULL, &effective);
    check(
        "assembly-paths-default-effective-mono-coreclr",
        effective.override_from_assembly_paths && effective.fallback_from_assembly_paths
        && strcmp(effective.mono_override, "/game/Mods/ModTek/lib") == 0
        && strcmp(effective.coreclr_override, effective.mono_override) == 0
        && strcmp(effective.mono_fallback, "/game/Mods/ModTek/lib/u2018/facade") == 0
        && strcmp(effective.coreclr_fallback, effective.mono_fallback) == 0
    );
    bh_resolve_effective_paths(&defaults_cfg, "6000.0.0f1", "/game", "/platform", "/target", '/', ':', 0, NULL, &effective);
    check(
        "assembly-paths-absent-default-retains-legacy",
        !effective.fallback_from_assembly_paths && strcmp(effective.mono_fallback, "/game/legacy-fallback") == 0
    );

    f = fopen(tmp_ini, "wb");
    if (f) {
        fprintf(f, "[AssemblyPaths]\nfallback=\n[UnityMono]\ndll_search_path_fallback=legacy-fallback\n");
        fclose(f);
    }
    check("assembly-paths-empty-default-config-load", bh_config_load(tmp_ini, &defaults_cfg) == 1);
    bh_resolve_effective_paths(&defaults_cfg, NULL, "/game", "/platform", "/target", '/', ':', 0, NULL, &effective);
    check(
        "assembly-paths-empty-default-disables-legacy",
        effective.fallback_from_assembly_paths && effective.mono_fallback[0] == '\0' && effective.coreclr_fallback[0] == '\0'
    );

    /* 1c. Unity version detection & path list resolution */
    char det_ver[64];
    const unsigned char buf_bare[] = "header\0" "2018.4.2f1" "\0footer";
    check(
        "detect-version-bare",
        bh_detect_unity_version_buffer(buf_bare, sizeof(buf_bare), det_ver, sizeof(det_ver)) == 1
        && strcmp(det_ver, "2018.4.2f1") == 0
    );
    const unsigned char buf_u6[] = "PrintSerializedFile\0" "2018.3.0a1" "\0...\0" "6000.6.12f1_ab2f669eaf9f" "\0";
    check(
        "detect-version-prefers-hash-over-2018.3.0a1",
        bh_detect_unity_version_buffer(buf_u6, sizeof(buf_u6), det_ver, sizeof(det_ver)) == 2
        && strcmp(det_ver, "6000.6.12f1") == 0
    );
    const unsigned char buf_invalid[] = "123.4.2f1 2018.4.2F1 2018.4.2";
    check("detect-version-rejects-invalid", bh_detect_unity_version_buffer(buf_invalid, sizeof(buf_invalid), det_ver, sizeof(det_ver)) == 0);
    const unsigned char buf_digit_boundary[] = "92018.4.2f1";
    check(
        "detect-version-digit-boundary",
        bh_detect_unity_version_buffer(buf_digit_boundary, sizeof(buf_digit_boundary), det_ver, sizeof(det_ver)) == 1
        && strcmp(det_ver, "92018.4.2f1") == 0
    );

    /* Streaming chunk-boundary test (>65536 bytes) */
    FILE *bf = fopen(tmp_bin, "wb");
    if (bf) {
        unsigned char pad[4096];
        memset(pad, 'X', sizeof(pad));
        for (int b = 0; b < 16; b++) {
            if (b == 0) {
                memcpy(pad + 100, "2018.3.0a1", 10);
            } else {
                memset(pad + 100, 'X', 10);
            }
            if (b == 15) {
                /* Offset 15*4096 + 4088 = 65528: straddles 65536 chunk boundary! */
                memcpy(pad + 4088, "6000.6.1", 8);
            }
            fwrite(pad, 1, sizeof(pad), bf);
        }
        const char tail[] = "2f1_ab2f669eaf9f\0trailing";
        fwrite(tail, 1, sizeof(tail), bf);
        fclose(bf);
    }
    check(
        "detect-version-file-chunk-straddle",
        bh_detect_unity_version_file(tmp_bin, det_ver, sizeof(det_ver)) == 2
        && strcmp(det_ver, "6000.6.12f1") == 0
    );

    char resolved_list[BH_MAX_PATH_LIST];
    bh_resolve_path_list(" Mods/ModTek/lib/u2018/ , , Mods/ModTek/lib ", "C:\\Game", '\\', ';', NULL, resolved_list, sizeof(resolved_list));
    check(
        "resolve-path-list-win",
        strcmp(resolved_list, "C:\\Game\\Mods\\ModTek\\lib\\u2018;C:\\Game\\Mods\\ModTek\\lib") == 0
    );
    bh_resolve_path_list("Mods/ModTek/lib/u6, Mods/ModTek/lib", "/opt/game", '/', ':', NULL, resolved_list, sizeof(resolved_list));
    check(
        "resolve-path-list-posix",
        strcmp(resolved_list, "/opt/game/Mods/ModTek/lib/u6:/opt/game/Mods/ModTek/lib") == 0
    );

    char search_paths[BH_MAX_PATH_LIST];
    bh_build_relative_search_paths(
        "C:\\Game",
        "C:\\Game\\Mods\\ModTek\\lib\\u2018;C:\\Game\\Mods\\ModTek\\lib",
        "C:/Game/BattleTech_Data/Managed;C:/Game/Mods/ModTek/lib;C:/Game2/Managed;C:/External/Mono",
        0,
        "C:\\Game\\Mods\\ModTek\\lib\\u2018\\fallback",
        '\\',
        ';',
        1,
        search_paths,
        sizeof(search_paths)
    );
    check(
        "build-relative-search-paths-win",
        strcmp(
            search_paths,
            "Mods\\ModTek\\lib\\u2018;Mods\\ModTek\\lib;BattleTech_Data\\Managed;Mods\\ModTek\\lib\\u2018\\fallback"
        ) == 0
    );

    const char win_null_orig[] = "C:\\Game\\Managed\0C:\\Game\\MonoBleedingEdge\0D:\\Outside\\Mono\0";
    bh_build_relative_search_paths(
        "C:\\Game",
        "C:\\Game\\Mods\\ModTek\\lib\\u6",
        win_null_orig,
        1,
        "",
        '\\',
        ';',
        1,
        search_paths,
        sizeof(search_paths)
    );
    check(
        "build-relative-search-paths-win-null-sep",
        strcmp(search_paths, "Mods\\ModTek\\lib\\u6;Managed;MonoBleedingEdge") == 0
    );

    bh_build_relative_search_paths(
        "/opt/game",
        "/opt/game/Mods/ModTek/lib/u2018:/opt/game/Mods/ModTek/lib",
        "/opt/game/Managed:/opt/outside:./Mods/Extra:../escape/bad",
        0,
        "/opt/game/Mods/ModTek/lib/u2018/fallback",
        '/',
        ':',
        0,
        search_paths,
        sizeof(search_paths)
    );
    check(
        "build-relative-search-paths-posix",
        strcmp(
            search_paths,
            "Mods/ModTek/lib/u2018:Mods/ModTek/lib:Managed:Mods/Extra:Mods/ModTek/lib/u2018/fallback"
        ) == 0
    );

    /* 2. BCL filter */
    check("bcl-system-dll", bh_is_bcl_dll("System.dll") == 1);
    check("bcl-system-valuetuple", bh_is_bcl_dll("System.ValueTuple.dll") == 1);
    check("bcl-microsoft", bh_is_bcl_dll("Microsoft.Win32.Primitives.dll") == 1);
    check("bcl-netstandard", bh_is_bcl_dll("netstandard.dll") == 1);
    check("bcl-mscorlib", bh_is_bcl_dll("mscorlib.dll") == 1);
    check("non-bcl-harmony", bh_is_bcl_dll("0Harmony.dll") == 0);
    check("non-bcl-game", bh_is_bcl_dll("Assembly-CSharp.dll") == 0);

    /* 3. Mono path rewrite & jit_init invocation */
    char *mono_path = bh_mono_rewrite_assemblies_path("C:\\Game\\BattleTech_Data\\Managed", "C:\\Game\\Mods\\ModTek\\lib\\mono472", NULL, ';');
    check("mono-assemblies-path-prepend", mono_path && strcmp(mono_path, "C:\\Game\\Mods\\ModTek\\lib\\mono472;C:\\Game\\BattleTech_Data\\Managed") == 0);
    free(mono_path);

    char *mono_path_fb = bh_mono_rewrite_assemblies_path("C:\\Game\\BattleTech_Data\\Managed", "", "C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades", ';');
    check("mono-assemblies-path-fallback-only", mono_path_fb && strcmp(mono_path_fb, "C:\\Game\\BattleTech_Data\\Managed;C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades") == 0);
    free(mono_path_fb);

    char *mono_path_both = bh_mono_rewrite_assemblies_path("C:\\Game\\BattleTech_Data\\Managed", "C:\\Game\\Mods\\ModTek\\lib\\mono472", "C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades", ';');
    check("mono-assemblies-path-both", mono_path_both && strcmp(mono_path_both, "C:\\Game\\Mods\\ModTek\\lib\\mono472;C:\\Game\\BattleTech_Data\\Managed;C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades") == 0);
    free(mono_path_both);

    const char mono_ns_in[] = "C:\\Game\\BattleTech_Data\\Managed\0C:\\Game\\MonoBleedingEdge\0";
    const char mono_ns_exp[] = "C:\\Game\\Mods\\ModTek\\lib\\mono472\0C:\\Game\\BattleTech_Data\\Managed\0C:\\Game\\MonoBleedingEdge\0";
    char *mono_ns = bh_mono_rewrite_assemblies_path_null_sep(mono_ns_in, "C:\\Game\\Mods\\ModTek\\lib\\mono472", NULL, ';');
    check("mono-assemblies-path-null-sep-prepend", mono_ns && memcmp(mono_ns, mono_ns_exp, sizeof(mono_ns_exp)) == 0);
    free(mono_ns);

    const char mono_ns_fb_exp[] = "C:\\Game\\BattleTech_Data\\Managed\0C:\\Game\\MonoBleedingEdge\0C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades\0";
    char *mono_ns_fb = bh_mono_rewrite_assemblies_path_null_sep(mono_ns_in, "", "C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades", ';');
    check("mono-assemblies-path-null-sep-fallback-only", mono_ns_fb && memcmp(mono_ns_fb, mono_ns_fb_exp, sizeof(mono_ns_fb_exp)) == 0);
    free(mono_ns_fb);

    const char mono_ns_both_exp[] = "C:\\Game\\Mods\\ModTek\\lib\\mono472\0C:\\Game\\BattleTech_Data\\Managed\0C:\\Game\\MonoBleedingEdge\0C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades\0";
    char *mono_ns_both = bh_mono_rewrite_assemblies_path_null_sep(mono_ns_in, "C:\\Game\\Mods\\ModTek\\lib\\mono472", "C:\\Game\\Mods\\ModTek\\lib\\mono472\\facades", ';');
    check("mono-assemblies-path-null-sep-both", mono_ns_both && memcmp(mono_ns_both, mono_ns_both_exp, sizeof(mono_ns_both_exp)) == 0);
    free(mono_ns_both);

    const char mono_ns_empty_exp[] = "C:\\Game\\Mods\\ModTek\\lib\\mono472\0";
    char *mono_ns_empty = bh_mono_rewrite_assemblies_path_null_sep("", "C:\\Game\\Mods\\ModTek\\lib\\mono472", NULL, ';');
    check("mono-assemblies-path-null-sep-empty", mono_ns_empty && memcmp(mono_ns_empty, mono_ns_empty_exp, sizeof(mono_ns_empty_exp)) == 0);
    free(mono_ns_empty);

    check("mono-assemblies-path-null-sep-noop", bh_mono_rewrite_assemblies_path_null_sep(mono_ns_in, "", "", ';') == NULL);

    bh_mono_api api;
    memset(&api, 0, sizeof(api));
    api.jit_init_version = mock_jit_init_version;
    api.jit_parse_options = mock_jit_parse_options;
    api.debug_init = mock_debug_init;
    api.thread_current = mock_thread_current;
    api.thread_set_main = mock_thread_set_main;
    api.domain_set_config = mock_domain_set_config;
    api.config_parse = mock_config_parse;
    api.domain_assembly_open = mock_domain_assembly_open;
    api.assembly_get_image = mock_assembly_get_image;
    api.class_from_name = mock_class_from_name;
    api.class_get_method_from_name = mock_class_get_method_from_name;
    api.runtime_invoke = mock_runtime_invoke;

    void *dom = bh_mono_on_jit_init(&api, &cfg, "C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll", "C:\\Game\\BattleTech.exe", "Unity Root Domain", "v4.0.30319");
    check("mono-jit-returned-domain", dom == g_mono_domain_buf);
    check("mono-doorstop-init-order", g_mono_init_order_ok);
    check(
        "mono-domain-set-config-paths",
        strcmp(g_mono_last_base_dir, "C:\\Game") == 0
        && strcmp(g_mono_last_cfg_file, "C:\\Game\\BattleTech.exe.config") == 0
    );
    check("mono-debugger-agent-option", g_mono_parse_called == 1 && strcmp(g_mono_last_opt, "--debugger-agent=transport=dt_socket,server=y,address=127.0.0.1:55559,suspend=n") == 0);
    check("mono-debug-init-called", g_mono_debug_called == 1);
    check("mono-doorstop-start-invoked", g_mono_invoke_called == 1 && strcmp(g_mono_last_asm, "C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll") == 0);

    void *dom2 = bh_mono_on_jit_init(&api, &cfg, "C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll", "C:\\Game\\BattleTech.exe", "Child Domain", "v4.0.30319");
    check("mono-oneshot-bootstrap-guard", dom2 == g_mono_domain_buf && g_mono_jit_called == 2 && g_mono_invoke_called == 1);

    /* 4. CoreCLR platform dir resolution + APP_PATHS + TPA + post-init redirect */
    reset_mock_paths();
    add_mock_path("C:\\Game\\Mods\\ModTek\\lib\\coreclr10");
    add_mock_path("C:\\Game\\Mods\\ModTek\\lib\\coreclr10\\0Harmony.dll");
    add_mock_path("C:\\Game\\Mods\\ModTek\\lib\\0Harmony.dll");
    add_mock_path("C:\\Game\\Mods\\ModTek\\lib\\netstandard.dll");
    add_mock_path("C:\\Game\\Mods\\ModTek\\lib\\u7\\fallback\\Assembly-CSharp.dll");
    add_mock_path("C:\\Game\\Managed\\Assembly-CSharp.dll");
    add_mock_path("C:\\Game\\Managed\\UnityEngine.CoreModule.dll");
    add_mock_path("C:\\Game\\Managed\\System.Runtime.dll");
    add_mock_path("C:\\Game\\Mods\\.modtek\\AssembliesShimmed\\Assembly-CSharp.dll");
    add_mock_path("C:\\Game\\Mods\\.modtek\\AssembliesInjected\\Assembly-CSharp.dll");
    add_mock_path("C:\\Game\\Mods\\.modtek\\AssembliesInjected\\UnityEngine.CoreModule.dll");

    char plat[BH_MAX_PATH];
    int found_plat = bh_coreclr_resolve_platform_dir("C:\\Game\\Mods\\ModTek\\lib", "coreclr10", '\\', mock_exists, plat, sizeof(plat));
    check("coreclr-resolve-coreclr10", found_plat == 1 && strcmp(plat, "C:\\Game\\Mods\\ModTek\\lib\\coreclr10") == 0);

    const char *core_ovr = "C:\\Game\\Mods\\ModTek\\lib\\coreclr10;C:\\Game\\Mods\\ModTek\\lib";
    const char *core_fb = "C:\\Game\\Mods\\ModTek\\lib\\u7\\fallback";
    char *app_paths = bh_coreclr_rewrite_app_paths("C:\\Game\\Managed", core_ovr, core_fb, "C:\\Game\\Mods\\ModTek\\lib", ';', 1);
    check(
        "coreclr-app-paths-order-no-dup-target",
        app_paths && strcmp(
            app_paths,
            "C:\\Game\\Mods\\ModTek\\lib\\coreclr10;C:\\Game\\Mods\\ModTek\\lib;C:\\Game\\Managed;C:\\Game\\Mods\\ModTek\\lib\\u7\\fallback"
        ) == 0
    );
    free(app_paths);

    char *app_paths_with_target = bh_coreclr_rewrite_app_paths("C:\\Game\\Managed", "C:\\Game\\Mods\\ModTek\\lib\\u7", "", "C:\\Game\\Mods\\ModTek\\lib", ';', 1);
    check(
        "coreclr-app-paths-appends-missing-target",
        app_paths_with_target && strcmp(
            app_paths_with_target,
            "C:\\Game\\Mods\\ModTek\\lib\\u7;C:\\Game\\Managed;C:\\Game\\Mods\\ModTek\\lib"
        ) == 0
    );
    free(app_paths_with_target);

    const char *tpa_in = "C:\\Game\\Managed\\System.Runtime.dll;C:\\Game\\Managed\\netstandard.dll;C:\\Game\\Managed\\0Harmony.dll;C:\\Game\\Managed\\Assembly-CSharp.dll";
    char *tpa_out = bh_coreclr_rewrite_tpa(tpa_in, "C:\\Game\\Managed\\", core_ovr, '\\', ';', 1, mock_exists);
    check(
        "coreclr-tpa-prefers-override-keeps-bcl-and-managed",
        tpa_out && strcmp(
            tpa_out,
            "C:\\Game\\Managed\\System.Runtime.dll;C:\\Game\\Managed\\netstandard.dll;C:\\Game\\Mods\\ModTek\\lib\\coreclr10\\0Harmony.dll;C:\\Game\\Managed\\Assembly-CSharp.dll"
        ) == 0
    );
    free(tpa_out);

    char redir[BH_MAX_PATH];
    int r1 = bh_coreclr_redirect_managed_path("C:\\Game\\Managed\\Assembly-CSharp.dll", "C:\\Game\\Managed\\", "C:\\Game", '\\', 1, mock_exists, redir, sizeof(redir), "test");
    check("coreclr-redirect-prefers-shimmed", r1 == 1 && strcmp(redir, "C:\\Game\\Mods\\.modtek\\AssembliesShimmed\\Assembly-CSharp.dll") == 0);

    int r2 = bh_coreclr_redirect_managed_path("C:\\Game\\Managed\\UnityEngine.CoreModule.dll", "C:\\Game\\Managed\\", "C:\\Game", '\\', 1, mock_exists, redir, sizeof(redir), "test");
    check("coreclr-redirect-falls-back-injected", r2 == 1 && strcmp(redir, "C:\\Game\\Mods\\.modtek\\AssembliesInjected\\UnityEngine.CoreModule.dll") == 0);

    int r3 = bh_coreclr_redirect_managed_path("C:\\Game\\Managed\\System.Runtime.dll", "C:\\Game\\Managed\\", "C:\\Game", '\\', 1, mock_exists, redir, sizeof(redir), "test");
    check("coreclr-redirect-skips-bcl", r3 == 0);

    int r4 = bh_coreclr_redirect_managed_path("C:\\Game\\Managed\\NonExistent.dll", "C:\\Game\\Managed\\", "C:\\Game", '\\', 1, mock_exists, redir, sizeof(redir), "test");
    check("coreclr-redirect-skips-missing-managed", r4 == 0);

    remove(tmp_ini);
    remove(tmp_bin);
    remove(tmp_log);

    printf("RESULT %s (%d failures)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
