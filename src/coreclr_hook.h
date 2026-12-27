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

/* Builds a bootstrap TPA: allowlisted framework entries from orig_tpa plus target_abs_path. Caller frees the result. */
char *bh_coreclr_build_tpa(
    const char *orig_tpa,
    const char *allowlist_csv,
    const char *target_abs_path,
    char path_sep,
    char list_sep,
    int case_insensitive
);

#endif
