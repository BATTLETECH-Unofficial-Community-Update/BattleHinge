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

/* Rewrites APP_PATHS to [override_dirs,] orig_app_paths [, fallback_dirs] [, target_dir if not already present]. Caller frees returned string. */
char *bh_coreclr_rewrite_app_paths(
    const char *orig_app_paths,
    const char *override_dirs,
    const char *fallback_dirs,
    const char *target_dir,
    char list_sep,
    int case_insensitive
);

/* Filters by exact basename; NULL input or allocation failure returns NULL. Caller frees the result. */
char *bh_coreclr_filter_tpa(const char *orig_tpa, const char *const *allowlist, size_t allowlist_count, char path_sep, char list_sep, int case_insensitive);

#endif
