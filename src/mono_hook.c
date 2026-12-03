#include "mono_hook.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BH_MONO_DEBUG_FORMAT_MONO 1

char *bh_mono_rewrite_assemblies_path(const char *unity_path, const char *override_abs_dir, char list_sep)
{
    if (!override_abs_dir || !override_abs_dir[0]) {
        return NULL;
    }
    const char *base = unity_path ? unity_path : "";
    size_t olen = strlen(override_abs_dir);
    size_t blen = strlen(base);
    size_t cap = olen + blen + 2;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }
    if (blen > 0) {
        snprintf(out, cap, "%s%c%s", override_abs_dir, list_sep, base);
    } else {
        snprintf(out, cap, "%s", override_abs_dir);
    }
    return out;
}

bh_mono_domain *bh_mono_on_jit_init(
    const bh_mono_api *api,
    const bh_config *cfg,
    const char *target_abs_path,
    const char *root_domain_name,
    const char *runtime_version
)
{
    if (!api || !api->jit_init_version) {
        bh_log("mono: missing mono_jit_init_version");
        return NULL;
    }

    if (cfg && cfg->mono_debug_enabled && api->jit_parse_options) {
        char dbg_opt[256];
        snprintf(
            dbg_opt,
            sizeof(dbg_opt),
            "--debugger-agent=transport=dt_socket,server=y,address=%s,suspend=%c",
            cfg->mono_debug_address[0] ? cfg->mono_debug_address : "127.0.0.1:55555",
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
    bh_mono_class *klass = img ? api->class_from_name(img, "Doorstop", "Entrypoint") : NULL;
    bh_mono_method *method = klass ? api->class_get_method_from_name(klass, "Start", 0) : NULL;
    if (!method) {
        bh_log("mono: Doorstop.Entrypoint.Start not found in %s", target_abs_path);
        return domain;
    }

    bh_mono_object *exc = NULL;
    bh_log("mono: invoking Doorstop.Entrypoint.Start in %s", target_abs_path);
    api->runtime_invoke(method, NULL, NULL, &exc);
    if (exc) {
        if (api->object_to_string && api->string_to_utf8) {
            bh_mono_object *exc2 = NULL;
            bh_mono_string *s = api->object_to_string(exc, &exc2);
            char *utf8 = s ? api->string_to_utf8(s) : NULL;
            bh_log("mono: Doorstop.Entrypoint.Start threw: %s", utf8 ? utf8 : "<unknown>");
            if (utf8 && api->mono_free) {
                api->mono_free(utf8);
            }
        } else {
            bh_log("mono: Doorstop.Entrypoint.Start threw an unhandled exception");
        }
    } else {
        bh_log("mono: Doorstop.Entrypoint.Start returned");
    }

    return domain;
}
