#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "posix_mock_runtime.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef void (*mono_set_assemblies_path_fn)(const char *);
typedef void *(*mono_jit_init_version_fn)(const char *, const char *);
typedef int (*coreclr_init_fn)(const char *, const char *, int, const char **, const char **, void **, unsigned int *);

static int read_file_text(const char *path, char *buf, size_t cap, int use_open64)
{
    int fd;
#if defined(__linux__)
    fd = use_open64 ? open64(path, O_RDONLY) : open(path, O_RDONLY);
#else
    (void)use_open64;
    fd = open(path, O_RDONLY);
#endif
    if (fd < 0) {
        return -1;
    }
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) {
        return -1;
    }
    buf[n] = '\0';
    return 0;
}

static int expect_true(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        return 1;
    }
    return 0;
}

static int expect_streq(const char *actual, const char *expected, const char *label)
{
    if (!actual || !expected || strcmp(actual, expected) != 0) {
        fprintf(stderr, "FAIL: %s (got '%s', expected '%s')\n", label, actual ? actual : "<null>", expected ? expected : "<null>");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s <mock_runtime> <mono|coreclr|coreclr-absent|coreclr-null|coreclr-empty|coreclr-missing|disabled> <game_dir>\n", argv[0]);
        return 2;
    }

    const char *runtime_path = argv[1];
    const char *mode = argv[2];
    const char *game_dir = argv[3];

    void *rt = dlopen(runtime_path, RTLD_LOCAL | RTLD_NOW);
    if (!rt) {
        fprintf(stderr, "dlopen(%s) failed: %s\n", runtime_path, dlerror());
        return 2;
    }

    mono_set_assemblies_path_fn p_set_path = (mono_set_assemblies_path_fn)dlsym(rt, "mono_set_assemblies_path");
    mono_jit_init_version_fn p_jit_init = (mono_jit_init_version_fn)dlsym(rt, "mono_jit_init_version");
    coreclr_init_fn p_coreclr_init = (coreclr_init_fn)dlsym(rt, "coreclr_initialize");
    bh_mock_get_state_fn p_get_state = (bh_mock_get_state_fn)dlsym(rt, "mock_get_state");
    bh_mock_read_file_fn p_read_file = (bh_mock_read_file_fn)dlsym(rt, "mock_read_file");

    if (!p_set_path || !p_jit_init || !p_coreclr_init || !p_get_state || !p_read_file) {
        fprintf(stderr, "missing expected symbols from mock runtime\n");
        dlclose(rt);
        return 2;
    }

    int failures = 0;

    if (strcmp(mode, "mono") == 0) {
        char orig_mono[2048];
        snprintf(orig_mono, sizeof(orig_mono), "%s/Managed:/orig/Other", game_dir);
        p_set_path(orig_mono);
        void *dom = p_jit_init("BattleTech", "v4.0.30319");
        failures += expect_true(dom != NULL, "mono_jit_init_version returned NULL");

        const bh_mock_state *st = p_get_state();
        char expected_paths[4096];
        snprintf(
            expected_paths,
            sizeof(expected_paths),
            "%s/Mods/ModTek/lib/u2018:%s/Mods/ModTek/lib:%s/Managed:/orig/Other:%s/Mods/ModTek/lib/u2018/fallback",
            game_dir,
            game_dir,
            game_dir,
            game_dir
        );
        char expected_target[1024];
        snprintf(expected_target, sizeof(expected_target), "%s/Mods/ModTek/lib/ModTek.Preloader.dll", game_dir);

        char expected_cfg[1024];
        snprintf(expected_cfg, sizeof(expected_cfg), "%s/posix_mock_host.config", game_dir);

        failures += expect_true(st->mono_start_calls == 1, "mono_start_calls != 1");
        failures += expect_true(st->thread_main_set == 1, "thread_main_set != 1");
        failures += expect_true(st->config_parsed == 1, "config_parsed != 1");
        failures += expect_streq(st->domain_base_dir, game_dir, "domain_base_dir mismatch");
        failures += expect_streq(st->domain_config_file, expected_cfg, "domain_config_file mismatch");
        failures += expect_streq(st->mono_assemblies_path, expected_paths, "mono_assemblies_path mismatch");
        failures += expect_true(getenv("BH_ASSEMBLY_SEARCH_PATHS") == NULL, "mono published BH_ASSEMBLY_SEARCH_PATHS");
        failures += expect_streq(st->opened_assembly, expected_target, "opened_assembly mismatch");
        failures += expect_streq(st->mono_namespace, "Doorstop", "mono entrypoint namespace mismatch");
        failures += expect_streq(st->mono_class, "Entrypoint", "mono entrypoint class mismatch");
        failures += expect_streq(st->mono_method, "Start", "mono entrypoint method mismatch");
        failures += expect_true(st->debug_format == 1, "debug_format != 1");
        failures += expect_true(strstr(st->debug_opt, "address=127.0.0.1:55555,suspend=n") != NULL, "debug_opt mismatch");
    } else if (strcmp(mode, "coreclr") == 0) {
        /* Where the player keeps Managed: "Data/Managed" lays out a macOS app's Contents/Resources. */
        const char *md = getenv("MOCK_MANAGED_DIR");
        if (!md || !md[0]) {
            md = "Managed";
        }
        char managed_asm[1024];
        char managed_bcl[1024];
        char orig_app[1024];
        char orig_tpa[4096];
        snprintf(managed_asm, sizeof(managed_asm), "%s/%s/Assembly-CSharp.dll", game_dir, md);
        snprintf(managed_bcl, sizeof(managed_bcl), "%s/%s/System.Runtime.dll", game_dir, md);
        snprintf(orig_app, sizeof(orig_app), "%s/%s", game_dir, md);
        snprintf(
            orig_tpa,
            sizeof(orig_tpa),
            "%s/%s/0Harmony.dll:%s/runtime/System.Private.CoreLib.dll:%s/%s/System.Runtime.dll:%s/%s/Assembly-CSharp.dll", game_dir, md, game_dir, game_dir, md, game_dir, md);

        char pre_buf[64] = "";
        failures += expect_true(read_file_text(managed_asm, pre_buf, sizeof(pre_buf), 0) == 0, "pre-init read failed");
        failures += expect_true(strcmp(pre_buf, "ORIG") == 0, "open redirected prematurely before coreclr_initialize");

        const char *keys[2] = { "APP_PATHS", "TRUSTED_PLATFORM_ASSEMBLIES" };
        const char *vals[2] = { orig_app, orig_tpa };
        void *host = NULL;
        unsigned int domain = 0;
        int rc = p_coreclr_init("/fake/BattleTech", "BattleTech", 2, keys, vals, &host, &domain);
        failures += expect_true(rc == 0, "coreclr_initialize failed");

        const bh_mock_state *st = p_get_state();
        char expected_app[4096];
        char expected_tpa[4096];
        snprintf(
            expected_app,
            sizeof(expected_app),
            "%s/Mods/ModTek/lib/u7:%s/Mods/ModTek/lib:%s/%s", game_dir, game_dir, game_dir, md);
        snprintf(
            expected_tpa,
            sizeof(expected_tpa),
            "%s/runtime/System.Private.CoreLib.dll", game_dir);

        failures += expect_true(st->coreclr_start_calls == 1, "coreclr_start_calls != 1");
        failures += expect_true(strcmp(st->app_paths, expected_app) == 0, "APP_PATHS rewrite mismatch");
        failures += expect_true(strcmp(st->tpa, expected_tpa) == 0, "TPA rewrite mismatch");
        failures += expect_true(getenv("BH_ASSEMBLY_SEARCH_PATHS") == NULL, "coreclr published BH_ASSEMBLY_SEARCH_PATHS");
        failures += expect_true(strcmp(st->delegate_assembly, "ModTek.Preloader") == 0, "delegate_assembly mismatch");
        failures += expect_streq(st->delegate_type, "Doorstop.Entrypoint", "delegate_type mismatch");
        failures += expect_streq(st->delegate_method, "Start", "delegate_method mismatch");

        failures += expect_streq(st->start_opened_text, "ORIG", "runtime open during entry point changed");

        char host_buf[64] = "";
        failures += expect_true(read_file_text(managed_asm, host_buf, sizeof(host_buf), 0) == 0, "host open failed");
        failures += expect_true(strcmp(host_buf, "ORIG") == 0, "open from outside the runtime was redirected");

        char post_buf[64] = "";
        failures += expect_true(p_read_file(managed_asm, post_buf, sizeof(post_buf), 0) == 0, "post-init open failed");
        failures += expect_true(strcmp(post_buf, "ORIG") == 0, "post-init runtime open changed");

        char bcl_buf[64] = "";
        failures += expect_true(p_read_file(managed_bcl, bcl_buf, sizeof(bcl_buf), 0) == 0, "bcl open failed");
        failures += expect_true(strcmp(bcl_buf, "BCL_ORIG") == 0, "BCL DLL should never be redirected");

#if defined(__linux__)
        char post64_buf[64] = "";
        failures += expect_true(p_read_file(managed_asm, post64_buf, sizeof(post64_buf), 1) == 0, "post-init open64 failed");
        failures += expect_true(strcmp(post64_buf, "ORIG") == 0, "post-init runtime open64 changed");
#endif
    } else if (strcmp(mode, "coreclr-absent") == 0 || strcmp(mode, "coreclr-null") == 0 || strcmp(mode, "coreclr-empty") == 0 || strcmp(mode, "coreclr-missing") == 0) {
        int absent = strcmp(mode, "coreclr-absent") == 0;
        int missing = strcmp(mode, "coreclr-missing") == 0;
        const char *keys[] = { absent ? "OTHER" : "APP_PATHS", absent ? "OTHER" : "TRUSTED_PLATFORM_ASSEMBLIES" };
        const char *vals[] = { absent ? "unchanged" : (strcmp(mode, "coreclr-null") == 0 ? NULL : ""), absent ? "unchanged" : (strcmp(mode, "coreclr-null") == 0 ? NULL : (missing ? "/runtime/Other.dll:/game/Assembly-CSharp.dll" : "")) };
        void *host = NULL;
        unsigned int domain = 0;
        int rc = p_coreclr_init("/fake/BattleTech", "BattleTech", 2, keys, vals, &host, &domain);
        failures += expect_true(rc == 0, "coreclr_initialize failed");
        if (!absent) {
            char expected_app[4096];
            snprintf(expected_app, sizeof(expected_app), "%s/Mods/ModTek/lib/u7:%s/Mods/ModTek/lib", game_dir, game_dir);
            failures += expect_streq(p_get_state()->app_paths, expected_app, "APP_PATHS rewrite mismatch");
        } else {
            failures += expect_streq(p_get_state()->app_paths, "", "absent APP_PATHS was added");
        }
        if (missing) {
            failures += expect_streq(p_get_state()->tpa, "", "missing allowlisted TPA entry was not filtered");
        }
    } else if (strcmp(mode, "disabled") == 0) {
        char managed_asm[1024];
        snprintf(managed_asm, sizeof(managed_asm), "%s/Managed/Assembly-CSharp.dll", game_dir);

        p_set_path("/orig/Managed");
        p_jit_init("BattleTech", "v4.0.30319");

        const char *keys[1] = { "APP_PATHS" };
        const char *vals[1] = { "/orig/Managed" };
        void *host = NULL;
        unsigned int domain = 0;
        p_coreclr_init("/fake/BattleTech", "BattleTech", 1, keys, vals, &host, &domain);

        const bh_mock_state *st = p_get_state();
        failures += expect_true(st->mono_start_calls == 0, "disabled mono_start_calls != 0");
        failures += expect_true(st->coreclr_start_calls == 0, "disabled coreclr_start_calls != 0");
        failures += expect_true(strcmp(st->mono_assemblies_path, "/orig/Managed") == 0, "disabled mono path modified");
        failures += expect_true(strcmp(st->app_paths, "/orig/Managed") == 0, "disabled APP_PATHS modified");
        failures += expect_true(getenv("BH_ASSEMBLY_SEARCH_PATHS") == NULL, "disabled set BH_ASSEMBLY_SEARCH_PATHS");

        char buf[64] = "";
        failures += expect_true(read_file_text(managed_asm, buf, sizeof(buf), 0) == 0, "disabled open failed");
        failures += expect_true(strcmp(buf, "ORIG") == 0, "disabled open redirected");
    } else {
        fprintf(stderr, "unknown mode: %s\n", mode);
        dlclose(rt);
        return 2;
    }

    dlclose(rt);
    if (failures == 0) {
        printf("PASS\tposix-smoke-%s\n", mode);
    }
    return failures ? 1 : 0;
}
