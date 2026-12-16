#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "posix_mock_runtime.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bh_mock_state g_state;
static int g_dummy_domain;
static int g_dummy_thread;
static int g_dummy_asm;
static int g_dummy_img;
static int g_dummy_klass;
static int g_dummy_method;
static int g_dummy_host;

#ifdef __APPLE__
/* The real libcoreclr.dylib opens assemblies through open$NOCANCEL, so the mock runtime must too. */
extern int mock_open_nocancel(const char *path, int oflag, ...) __asm("_open$NOCANCEL");
#endif

static void capture_env_search_paths(void)
{
    const char *v = getenv("BH_ASSEMBLY_SEARCH_PATHS");
    snprintf(g_state.env_search_paths, sizeof(g_state.env_search_paths), "%s", v ? v : "");
}

int mock_read_file(const char *path, char *buf, size_t cap, int use_open64)
{
#if defined(__linux__)
    int fd = use_open64 ? open64(path, O_RDONLY) : open(path, O_RDONLY);
#else
    (void)use_open64;
    int fd = mock_open_nocancel(path, O_RDONLY);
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

static void mock_coreclr_start(void)
{
    capture_env_search_paths();
    /* ModTek's preloader loads the shimmed Assembly-CSharp here; coreclr binds it to its TPA path. */
    const char *asm_path = strrchr(g_state.tpa, ':');
    if (asm_path) {
        mock_read_file(asm_path + 1, g_state.start_opened_text, sizeof(g_state.start_opened_text), 1);
    }
    g_state.coreclr_start_calls++;
}

void mono_set_assemblies_path(const char *path)
{
    snprintf(g_state.mono_assemblies_path, sizeof(g_state.mono_assemblies_path), "%s", path ? path : "");
}

void mono_jit_parse_options(int argc, char *argv[])
{
    if (argc > 0 && argv && argv[0]) {
        snprintf(g_state.debug_opt, sizeof(g_state.debug_opt), "%s", argv[0]);
    }
}

void mono_debug_init(int format)
{
    g_state.debug_format = format;
}

void *mono_jit_init_version(const char *root_domain_name, const char *runtime_version)
{
    (void)root_domain_name;
    (void)runtime_version;
    return &g_dummy_domain;
}

void *mono_thread_current(void)
{
    return &g_dummy_thread;
}

void mono_thread_set_main(void *thread)
{
    if (thread == &g_dummy_thread) {
        g_state.thread_main_set++;
    }
}

void mono_domain_set_config(void *domain, const char *base_dir, const char *config_file_name)
{
    if (domain == &g_dummy_domain) {
        snprintf(g_state.domain_base_dir, sizeof(g_state.domain_base_dir), "%s", base_dir ? base_dir : "");
        snprintf(g_state.domain_config_file, sizeof(g_state.domain_config_file), "%s", config_file_name ? config_file_name : "");
    }
}

void mono_config_parse(const char *filename)
{
    if (!filename) {
        g_state.config_parsed++;
    }
}

void *mono_domain_assembly_open(void *domain, const char *name)
{
    (void)domain;
    snprintf(g_state.opened_assembly, sizeof(g_state.opened_assembly), "%s", name ? name : "");
    return &g_dummy_asm;
}

void *mono_assembly_get_image(void *assembly)
{
    (void)assembly;
    return &g_dummy_img;
}

void *mono_class_from_name(void *image, const char *ns, const char *name)
{
    (void)image;
    if (ns && name && strcmp(ns, "Doorstop") == 0 && strcmp(name, "Entrypoint") == 0) {
        return &g_dummy_klass;
    }
    return NULL;
}

void *mono_class_get_method_from_name(void *klass, const char *name, int param_count)
{
    (void)klass;
    if (name && strcmp(name, "Start") == 0 && param_count == 0) {
        return &g_dummy_method;
    }
    return NULL;
}

void *mono_runtime_invoke(void *method, void *obj, void **params, void **exc)
{
    (void)method;
    (void)obj;
    (void)params;
    if (exc) {
        *exc = NULL;
    }
    capture_env_search_paths();
    g_state.mono_start_calls++;
    return NULL;
}

void *mono_object_to_string(void *obj, void **exc)
{
    (void)obj;
    if (exc) {
        *exc = NULL;
    }
    return NULL;
}

char *mono_string_to_utf8(void *str)
{
    (void)str;
    return NULL;
}

void mono_free(void *ptr)
{
    (void)ptr;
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
    (void)exe_path;
    (void)app_domain_friendly_name;
    for (int i = 0; i < property_count; i++) {
        if (!property_keys || !property_keys[i] || !property_values || !property_values[i]) {
            continue;
        }
        if (strcmp(property_keys[i], "APP_PATHS") == 0) {
            snprintf(g_state.app_paths, sizeof(g_state.app_paths), "%s", property_values[i]);
        } else if (strcmp(property_keys[i], "TRUSTED_PLATFORM_ASSEMBLIES") == 0) {
            snprintf(g_state.tpa, sizeof(g_state.tpa), "%s", property_values[i]);
        }
    }
    if (host_handle) {
        *host_handle = &g_dummy_host;
    }
    if (domain_id) {
        *domain_id = 1;
    }
    return 0;
}

int coreclr_create_delegate(
    void *host_handle,
    unsigned int domain_id,
    const char *assembly_name,
    const char *type_name,
    const char *method_name,
    void **delegate_out
)
{
    (void)host_handle;
    (void)domain_id;
    snprintf(g_state.delegate_assembly, sizeof(g_state.delegate_assembly), "%s", assembly_name ? assembly_name : "");
    snprintf(g_state.delegate_type, sizeof(g_state.delegate_type), "%s", type_name ? type_name : "");
    snprintf(g_state.delegate_method, sizeof(g_state.delegate_method), "%s", method_name ? method_name : "");
    if (delegate_out) {
        union {
            void (*fn)(void);
            void *ptr;
        } u;
        u.fn = mock_coreclr_start;
        *delegate_out = u.ptr;
    }
    return 0;
}

const bh_mock_state *mock_get_state(void)
{
    return &g_state;
}
