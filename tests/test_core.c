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
static char g_mono_last_ns[128];
static char g_mono_last_class[128];
static char g_mono_last_method[128];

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
    if (!ns || !name) {
        return NULL;
    }
    snprintf(g_mono_last_ns, sizeof(g_mono_last_ns), "%s", ns);
    snprintf(g_mono_last_class, sizeof(g_mono_last_class), "%s", name);
    return g_mono_class_buf;
}

static bh_mono_method *mock_class_get_method_from_name(bh_mono_class *k, const char *name, int argc)
{
    (void)k;
    if (!name || argc != 0) {
        return NULL;
    }
    snprintf(g_mono_last_method, sizeof(g_mono_last_method), "%s", name);
    return g_mono_method_buf;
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
    const char *tmp_log = "bh_test.log";
    bh_log_init(tmp_log);

    /* INI parsing (BOM + CRLF + comments; old path sections are ignored). */
    FILE *f = fopen(tmp_ini, "wb");
    if (f) {
        const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        fwrite(bom, 1, 3, f);
        fprintf(f, "[General]\r\nenabled=true\r\ntarget_assembly=Mods\\ModTek\\lib\\ModTek.Preloader.dll\r\n");
        fprintf(f, "[AssemblyPaths]\r\n2018.override = Mods/ModTek/lib/u2018\r\n");
        fprintf(f, "[UnityMono]\r\ndebug_enabled=true\r\ndebug_address=127.0.0.1:55559\r\ndebug_suspend=false\r\n");
        fprintf(f, "[CoreCLR]\r\ntpa_allowlist=Custom.Core.dll, Custom.*\r\n");
        fclose(f);
    }
    bh_config cfg;
    check("config-load-ok", bh_config_load(tmp_ini, &cfg) == 1);
    check("config-enabled-true", cfg.enabled == 1);
    check("config-target", strcmp(cfg.target_assembly, "Mods\\ModTek\\lib\\ModTek.Preloader.dll") == 0);
    check("config-mono-debug-on", cfg.mono_debug_enabled == 1);
    check("config-mono-debug-addr", strcmp(cfg.mono_debug_address, "127.0.0.1:55559") == 0);
    check("config-mono-debug-suspend", cfg.mono_debug_suspend == 0);
    check("config-coreclr-tpa-allowlist", strcmp(cfg.coreclr_tpa_allowlist, "Custom.Core.dll, Custom.*") == 0);

    bh_config missing_cfg;
    check(
        "config-missing-defaults",
        bh_config_load("does_not_exist_bh.ini", &missing_cfg) == 0
        && missing_cfg.enabled == 1
        && missing_cfg.target_assembly[0] == '\0'
        && strcmp(missing_cfg.mono_debug_address, BH_DEFAULT_MONO_DEBUG_ADDRESS) == 0
        && missing_cfg.coreclr_tpa_allowlist[0] == '\0'
    );

    /* Mono path rewrite: singular target lib directory prepended to Unity's path. */
    char *mono_path = bh_mono_rewrite_assemblies_path("C:\\Game\\BattleTech_Data\\Managed", "C:\\Game\\Mods\\ModTek\\lib", ';');
    check("mono-path-prepend", mono_path && strcmp(mono_path, "C:\\Game\\Mods\\ModTek\\lib;C:\\Game\\BattleTech_Data\\Managed") == 0);
    free(mono_path);
    mono_path = bh_mono_rewrite_assemblies_path("", "C:\\Game\\Mods\\ModTek\\lib", ';');
    check("mono-path-empty-base", mono_path && strcmp(mono_path, "C:\\Game\\Mods\\ModTek\\lib") == 0);
    free(mono_path);
    check("mono-path-empty-lib-noop", bh_mono_rewrite_assemblies_path("C:\\Managed", "", ';') == NULL);

    const char mono_ns_in[] = "C:\\Game\\BattleTech_Data\\Managed\0C:\\Game\\MonoBleedingEdge\0";
    const char mono_ns_exp[] = "C:\\Game\\Mods\\ModTek\\lib\0C:\\Game\\BattleTech_Data\\Managed\0C:\\Game\\MonoBleedingEdge\0";
    char *mono_ns = bh_mono_rewrite_assemblies_path_null_sep(mono_ns_in, "C:\\Game\\Mods\\ModTek\\lib", ';');
    check("mono-path-null-sep-prepend", mono_ns && memcmp(mono_ns, mono_ns_exp, sizeof(mono_ns_exp)) == 0);
    free(mono_ns);
    const char mono_ns_empty_exp[] = "C:\\Game\\Mods\\ModTek\\lib\0\0";
    mono_ns = bh_mono_rewrite_assemblies_path_null_sep("", "C:\\Game\\Mods\\ModTek\\lib", ';');
    check("mono-path-null-sep-empty-base", mono_ns && memcmp(mono_ns, mono_ns_empty_exp, sizeof(mono_ns_empty_exp)) == 0);
    free(mono_ns);
    check("mono-path-null-sep-empty-lib-noop", bh_mono_rewrite_assemblies_path_null_sep(mono_ns_in, "", ';') == NULL);

    /* Mono jit_init invocation */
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
    check(
        "mono-fixed-entrypoint-invoked",
        g_mono_invoke_called == 1
        && strcmp(g_mono_last_asm, "C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll") == 0
        && strcmp(g_mono_last_ns, "Doorstop") == 0
        && strcmp(g_mono_last_class, "Entrypoint") == 0
        && strcmp(g_mono_last_method, "Start") == 0
    );

    void *dom2 = bh_mono_on_jit_init(&api, &cfg, "C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll", "C:\\Game\\BattleTech.exe", "Child Domain", "v4.0.30319");
    check("mono-oneshot-bootstrap-guard", dom2 == g_mono_domain_buf && g_mono_jit_called == 2 && g_mono_invoke_called == 1);

    /* CoreCLR minimal bootstrap TPA */
    const char *framework_allowlist = "System.Private.CoreLib.dll, netstandard.dll, mscorlib.dll, System.*, Microsoft.*";
    char *tpa = bh_coreclr_build_tpa(
        "C:\\fake\\NotSystem.Private.CoreLib.dll;C:/Runtime/sYsTeM.pRiVaTe.CoReLiB.DlL;C:\\game\\Assembly-CSharp.dll;C:\\other\\System.Linq.dll;C:\\rt\\netstandard.dll;",
        framework_allowlist,
        "C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll", '\\', ';', 1);
    check(
        "coreclr-tpa-win-framework-and-target",
        tpa && strcmp(tpa, "C:/Runtime/sYsTeM.pRiVaTe.CoReLiB.DlL;C:\\other\\System.Linq.dll;C:\\rt\\netstandard.dll;C:\\Game\\Mods\\ModTek\\lib\\ModTek.Preloader.dll") == 0
    );
    free(tpa);

    tpa = bh_coreclr_build_tpa(
        ":/runtime/System.Private.CoreLib.dll:/runtime/system.linq.dll:/game/Assembly-CSharp.dll:/runtime/System.Text.RegularExpressions.dll",
        framework_allowlist,
        "/game/Mods/ModTek/lib/ModTek.Preloader.dll", '/', ':', 0);
    check(
        "coreclr-tpa-posix-case-sensitive",
        tpa && strcmp(tpa, "/runtime/System.Private.CoreLib.dll:/runtime/System.Text.RegularExpressions.dll:/game/Mods/ModTek/lib/ModTek.Preloader.dll") == 0
    );
    free(tpa);

    tpa = bh_coreclr_build_tpa(
        "/rt/System.Runtime.dll:/game/Other.dll",
        framework_allowlist,
        "/rt/System.Runtime.dll", '/', ':', 0);
    check("coreclr-tpa-no-duplicate-target", tpa && strcmp(tpa, "/rt/System.Runtime.dll") == 0);
    free(tpa);

    tpa = bh_coreclr_build_tpa("/game/Other.dll", framework_allowlist, "/game/Mods/ModTek/lib/ModTek.Preloader.dll", '/', ':', 0);
    check("coreclr-tpa-target-only-when-none-allowed", tpa && strcmp(tpa, "/game/Mods/ModTek/lib/ModTek.Preloader.dll") == 0);
    free(tpa);

    check("coreclr-tpa-null", bh_coreclr_build_tpa(NULL, framework_allowlist, "/target.dll", '/', ':', 0) == NULL);
    tpa = bh_coreclr_build_tpa("/game/Assembly-CSharp.dll:/game/Custom.Core.dll:/game/Custom.Lib.dll", "Custom.*", "/game/Target.dll", '/', ':', 0);
    check("coreclr-tpa-configurable-allowlist", tpa && strcmp(tpa, "/game/Custom.Core.dll:/game/Custom.Lib.dll:/game/Target.dll") == 0);
    free(tpa);

    remove(tmp_ini);
    remove(tmp_log);

    printf("%s\n", g_failures ? "CORE TESTS FAILED" : "CORE TESTS PASSED");
    return g_failures ? 1 : 0;
}
