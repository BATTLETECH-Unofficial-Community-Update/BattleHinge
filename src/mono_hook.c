#include "mono_hook.h"
#include "config.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BH_MONO_DEBUG_FORMAT_MONO 1

static int g_mono_bootstrapped;

static void derive_app_base_dir(const char *app_path, char *base_dir, size_t cap)
{
    if (!base_dir || cap == 0) {
        return;
    }
    snprintf(base_dir, cap, "%s", app_path ? app_path : "");
    char *slash = NULL;
    for (char *p = base_dir; *p; p++) {
        if (*p == '/' || *p == '\\') {
            slash = p;
        }
    }
    if (!slash) {
        snprintf(base_dir, cap, "%s", ".");
        return;
    }
    if (slash == base_dir || (slash == base_dir + 2 && base_dir[1] == ':')) {
        slash[1] = '\0';
        return;
    }
    *slash = '\0';
}

static void append_list_entries_null_sep(char *out, size_t *used, const char *abs_list, char list_sep)
{
    if (!abs_list || !abs_list[0]) {
        return;
    }
    const char *seg = abs_list;
    while (*seg) {
        const char *sep = strchr(seg, list_sep);
        size_t slen = sep ? (size_t)(sep - seg) : strlen(seg);
        if (slen > 0) {
            memcpy(out + *used, seg, slen);
            *used += slen;
            out[(*used)++] = '\0';
        }
        seg = sep ? sep + 1 : seg + slen;
    }
}

char *bh_mono_rewrite_assemblies_path(
    const char *unity_path,
    const char *override_abs_dir,
    const char *fallback_abs_dir,
    char list_sep
)
{
    int has_override = override_abs_dir && override_abs_dir[0];
    int has_fallback = fallback_abs_dir && fallback_abs_dir[0];
    if (!has_override && !has_fallback) {
        return NULL;
    }
    const char *base = unity_path ? unity_path : "";
    size_t olen = has_override ? strlen(override_abs_dir) : 0;
    size_t blen = strlen(base);
    size_t flen = has_fallback ? strlen(fallback_abs_dir) : 0;
    size_t cap = olen + blen + flen + 4;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }
    size_t used = 0;
    if (has_override) {
        memcpy(out + used, override_abs_dir, olen);
        used += olen;
    }
    if (blen > 0) {
        if (used > 0) {
            out[used++] = list_sep;
        }
        memcpy(out + used, base, blen);
        used += blen;
    }
    if (has_fallback) {
        if (used > 0) {
            out[used++] = list_sep;
        }
        memcpy(out + used, fallback_abs_dir, flen);
        used += flen;
    }
    out[used] = '\0';
    return out;
}

char *bh_mono_rewrite_assemblies_path_null_sep(
    const char *unity_null_sep,
    const char *override_abs_list,
    const char *fallback_abs_list,
    char list_sep
)
{
    size_t olen = override_abs_list ? strlen(override_abs_list) : 0;
    size_t flen = fallback_abs_list ? strlen(fallback_abs_list) : 0;
    if (olen == 0 && flen == 0) {
        return NULL;
    }

    size_t ulen = 0;
    if (unity_null_sep) {
        const char *p = unity_null_sep;
        while (*p) {
            p += strlen(p) + 1;
        }
        ulen = (size_t)(p - unity_null_sep);
    }

    size_t cap = olen + 1 + ulen + flen + 1 + 2;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }

    size_t used = 0;
    append_list_entries_null_sep(out, &used, override_abs_list, list_sep);
    size_t override_bytes = used;

    if (ulen > 0) {
        memcpy(out + used, unity_null_sep, ulen);
        used += ulen;
    }

    size_t before_fallback = used;
    append_list_entries_null_sep(out, &used, fallback_abs_list, list_sep);
    size_t fallback_bytes = used - before_fallback;

    if (override_bytes == 0 && fallback_bytes == 0) {
        free(out);
        return NULL;
    }

    out[used++] = '\0';
    return out;
}

bh_mono_domain *bh_mono_on_jit_init(
    const bh_mono_api *api,
    const bh_config *cfg,
    const char *target_abs_path,
    const char *app_path,
    const char *root_domain_name,
    const char *runtime_version
)
{
    if (!api || !api->jit_init_version) {
        bh_log("mono: missing mono_jit_init_version");
        return NULL;
    }

    if (!g_mono_bootstrapped && cfg && cfg->mono_debug_enabled && api->jit_parse_options) {
        char dbg_opt[256];
        snprintf(
            dbg_opt,
            sizeof(dbg_opt),
            "--debugger-agent=transport=dt_socket,server=y,address=%s,suspend=%c",
            cfg->mono_debug_address[0] ? cfg->mono_debug_address : BH_DEFAULT_MONO_DEBUG_ADDRESS,
            cfg->mono_debug_suspend ? 'y' : 'n'
        );
        char *argv[1] = { dbg_opt };
        api->jit_parse_options(1, argv);
        if (api->debug_init) {
            api->debug_init(BH_MONO_DEBUG_FORMAT_MONO);
        }
        bh_log("mono: debugger enabled (%s)", dbg_opt);
    }

    bh_mono_domain *domain = api->jit_init_version(root_domain_name, runtime_version);
    bh_log("mono_jit_init_version(%s, %s) -> %p", root_domain_name ? root_domain_name : "", runtime_version ? runtime_version : "", domain);
    if (!domain || !target_abs_path || !target_abs_path[0]) {
        return domain;
    }
    if (g_mono_bootstrapped) {
        bh_log("mono: already bootstrapped; skipping");
        return domain;
    }
    g_mono_bootstrapped = 1;

    if (api->thread_set_main && api->thread_current) {
        bh_mono_thread *t = api->thread_current();
        if (t) {
            api->thread_set_main(t);
        }
    }

    if (api->domain_set_config && app_path && app_path[0]) {
        char config_path[BH_MAX_PATH];
        size_t alen = strlen(app_path);
        if (alen + sizeof(".config") <= sizeof(config_path)) {
            memcpy(config_path, app_path, alen);
            memcpy(config_path + alen, ".config", sizeof(".config"));
            char base_dir[BH_MAX_PATH];
            derive_app_base_dir(app_path, base_dir, sizeof(base_dir));
            bh_log("mono: domain config base=%s config=%s", base_dir, config_path);
            api->domain_set_config(domain, base_dir, config_path);
        }
    }

    if (api->config_parse) {
        bh_log("mono: parsing default configuration");
        api->config_parse(NULL);
    }

    if (!api->domain_assembly_open || !api->assembly_get_image || !api->class_from_name
        || !api->class_get_method_from_name || !api->runtime_invoke) {
        bh_log("mono: required Mono embedding exports missing; cannot invoke %s", target_abs_path);
        return domain;
    }

    bh_mono_assembly *asm_obj = api->domain_assembly_open(domain, target_abs_path);
    if (!asm_obj) {
        bh_log("mono: mono_domain_assembly_open failed for %s", target_abs_path);
        return domain;
    }

    bh_mono_image *img = api->assembly_get_image(asm_obj);
    bh_mono_class *klass = img ? api->class_from_name(img, BH_ENTRYPOINT_NAMESPACE, BH_ENTRYPOINT_CLASS) : NULL;
    bh_mono_method *method = klass ? api->class_get_method_from_name(klass, BH_ENTRYPOINT_METHOD, 0) : NULL;
    if (!method) {
        bh_log("mono: %s not found in %s", BH_ENTRYPOINT_FULL_NAME, target_abs_path);
        return domain;
    }

    bh_mono_object *exc = NULL;
    bh_log("mono: invoking %s in %s", BH_ENTRYPOINT_FULL_NAME, target_abs_path);
    api->runtime_invoke(method, NULL, NULL, &exc);
    if (exc) {
        if (api->object_to_string && api->string_to_utf8) {
            bh_mono_object *exc2 = NULL;
            bh_mono_string *s = api->object_to_string(exc, &exc2);
            char *utf8 = s ? api->string_to_utf8(s) : NULL;
            bh_log("mono: %s threw: %s", BH_ENTRYPOINT_FULL_NAME, utf8 ? utf8 : "<unknown>");
            if (utf8 && api->mono_free) {
                api->mono_free(utf8);
            }
        } else {
            bh_log("mono: %s threw an unhandled exception", BH_ENTRYPOINT_FULL_NAME);
        }
    } else {
        bh_log("mono: %s returned", BH_ENTRYPOINT_FULL_NAME);
    }

    return domain;
}
