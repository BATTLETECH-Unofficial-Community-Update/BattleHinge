#ifndef BH_CORECLR_HOOK_H
#define BH_CORECLR_HOOK_H

#include <stddef.h>

typedef int (*bh_coreclr_initialize_fn)(
    const char *exe_path,
    const char *app_domain_friendly_name,
    int property_count,
    const char **property_keys,
    const char **property_values,
    void **host_handle,
    unsigned int *domain_id
);

typedef int (*bh_coreclr_create_delegate_fn)(
    void *host_handle,
    unsigned int domain_id,
    const char *assembly_name,
    const char *type_name,
    const char *method_name,
    void **delegate_out
);

typedef int (*bh_path_exists_fn)(const char *path);

/* Finds <target_dir>/<configured_subdir> (e.g. coreclr10), falling back to <target_dir>/net10. */
int bh_coreclr_resolve_platform_dir(
    const char *target_dir,
    const char *configured_subdir,
    char path_sep,
    bh_path_exists_fn dir_exists,
    char *out,
    size_t out_cap
);

/* Rewrites APP_PATHS to [override_dirs,] orig_app_paths [, fallback_dirs] [, target_dir if not already present]. Caller frees returned string. */
char *bh_coreclr_rewrite_app_paths(
    const char *orig_app_paths,
    const char *override_dirs,
    const char *fallback_dirs,
    const char *target_dir,
    char list_sep,
    int case_insensitive
);

/* Rewrites non-BCL Managed/<Name>.dll TPA entries using override_dirs left-to-right. */
char *bh_coreclr_rewrite_tpa(
    const char *orig_tpa,
    const char *managed_dir_with_sep,
    const char *override_dirs,
    char path_sep,
    char list_sep,
    int case_insensitive,
    bh_path_exists_fn file_exists
);

/* Redirects existing non-BCL Managed/<Name>.dll to AssembliesShimmed, AssembliesInjected, or AssembliesOverride. */
int bh_coreclr_redirect_managed_path(
    const char *path,
    const char *managed_dir_with_sep,
    const char *game_dir,
    char path_sep,
    int case_insensitive,
    bh_path_exists_fn file_exists,
    char *out,
    size_t out_cap,
    const char *via
);

#endif
