#ifndef BH_MONO_HOOK_H
#define BH_MONO_HOOK_H

#include "config.h"

typedef void bh_mono_domain;
typedef void bh_mono_thread;
typedef void bh_mono_assembly;
typedef void bh_mono_image;
typedef void bh_mono_class;
typedef void bh_mono_method;
typedef void bh_mono_object;
typedef void bh_mono_string;

typedef void (*bh_mono_set_assemblies_path_fn)(const char *path);
typedef void (*bh_mono_set_assemblies_path_null_sep_fn)(const char *path);
typedef bh_mono_domain *(*bh_mono_jit_init_version_fn)(const char *root_domain_name, const char *runtime_version);
typedef void (*bh_mono_jit_parse_options_fn)(int argc, char *argv[]);
typedef void (*bh_mono_debug_init_fn)(int format);
typedef bh_mono_thread *(*bh_mono_thread_current_fn)(void);
typedef void (*bh_mono_thread_set_main_fn)(bh_mono_thread *thread);
typedef void (*bh_mono_domain_set_config_fn)(bh_mono_domain *domain, const char *base_dir, const char *config_file_name);
typedef void (*bh_mono_config_parse_fn)(const char *filename);
typedef bh_mono_assembly *(*bh_mono_domain_assembly_open_fn)(bh_mono_domain *domain, const char *name);
typedef bh_mono_image *(*bh_mono_assembly_get_image_fn)(bh_mono_assembly *assembly);
typedef bh_mono_class *(*bh_mono_class_from_name_fn)(bh_mono_image *image, const char *name_space, const char *name);
typedef bh_mono_method *(*bh_mono_class_get_method_from_name_fn)(bh_mono_class *klass, const char *name, int param_count);
typedef bh_mono_object *(*bh_mono_runtime_invoke_fn)(bh_mono_method *method, void *obj, void **params, bh_mono_object **exc);
typedef bh_mono_string *(*bh_mono_object_to_string_fn)(bh_mono_object *obj, bh_mono_object **exc);
typedef char *(*bh_mono_string_to_utf8_fn)(bh_mono_string *str);
typedef void (*bh_mono_free_fn)(void *ptr);

typedef struct bh_mono_api {
    bh_mono_set_assemblies_path_fn set_assemblies_path;
    bh_mono_set_assemblies_path_null_sep_fn set_assemblies_path_null_sep;
    bh_mono_jit_init_version_fn jit_init_version;
    bh_mono_jit_parse_options_fn jit_parse_options;
    bh_mono_debug_init_fn debug_init;
    bh_mono_thread_current_fn thread_current;
    bh_mono_thread_set_main_fn thread_set_main;
    bh_mono_domain_set_config_fn domain_set_config;
    bh_mono_config_parse_fn config_parse;
    bh_mono_domain_assembly_open_fn domain_assembly_open;
    bh_mono_assembly_get_image_fn assembly_get_image;
    bh_mono_class_from_name_fn class_from_name;
    bh_mono_class_get_method_from_name_fn class_get_method_from_name;
    bh_mono_runtime_invoke_fn runtime_invoke;
    bh_mono_object_to_string_fn object_to_string;
    bh_mono_string_to_utf8_fn string_to_utf8;
    bh_mono_free_fn mono_free;
} bh_mono_api;

/* Returns heap-allocated combined path ([override + sep +] unity_path [+ sep + fallback]), or NULL if both are empty. */
char *bh_mono_rewrite_assemblies_path(
    const char *unity_path,
    const char *override_abs_dir,
    const char *fallback_abs_dir,
    char list_sep
);

/* Returns heap-allocated double-null-terminated multi-string ([override entries,] unity_null_sep entries [, fallback entries]), or NULL if both are empty. */
char *bh_mono_rewrite_assemblies_path_null_sep(
    const char *unity_null_sep,
    const char *override_abs_list,
    const char *fallback_abs_list,
    char list_sep
);

/* Runs optional Mono soft debugger setup, invokes jit_init_version, then runs Doorstop.Entrypoint.Start. */
bh_mono_domain *bh_mono_on_jit_init(
    const bh_mono_api *api,
    const bh_config *cfg,
    const char *target_abs_path,
    const char *app_path,
    const char *root_domain_name,
    const char *runtime_version
);

#endif
