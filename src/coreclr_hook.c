#include "coreclr_hook.h"
#include "config.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int prefix_matches(const char *str, const char *prefix, size_t prefix_len, int case_insensitive)
{
    if (case_insensitive) {
        return bh_strncasecmp(str, prefix, prefix_len) == 0;
    }
    return strncmp(str, prefix, prefix_len) == 0;
}

int bh_coreclr_resolve_platform_dir(
    const char *target_dir,
    const char *configured_subdir,
    char path_sep,
    bh_path_exists_fn dir_exists,
    char *out,
    size_t out_cap
)
{
    if (!out || out_cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!target_dir || !target_dir[0] || !dir_exists) {
        return 0;
    }

    const char *candidates[2] = {
        (configured_subdir && configured_subdir[0]) ? configured_subdir : "coreclr10",
        "net10"
    };

    for (int i = 0; i < 2; i++) {
        if (i == 1 && bh_strcasecmp(candidates[0], candidates[1]) == 0) {
            continue;
        }
        char cand[BH_MAX_PATH];
        bh_join_path(cand, sizeof(cand), target_dir, candidates[i], path_sep);
        if (dir_exists(cand)) {
            snprintf(out, out_cap, "%s", cand);
            return 1;
        }
    }
    return 0;
}

char *bh_coreclr_rewrite_app_paths(
    const char *orig_app_paths,
    const char *platform_dir,
    const char *target_dir,
    char list_sep
)
{
    const char *base = orig_app_paths ? orig_app_paths : "";
    const char *plat = (platform_dir && platform_dir[0]) ? platform_dir : NULL;
    const char *targ = (target_dir && target_dir[0]) ? target_dir : NULL;

    size_t cap = strlen(base) + (plat ? strlen(plat) + 1 : 0) + (targ ? strlen(targ) + 1 : 0) + 4;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }

    if (plat && targ) {
        snprintf(out, cap, "%s%c%s%c%s", base, list_sep, plat, list_sep, targ);
    } else if (plat) {
        snprintf(out, cap, "%s%c%s", base, list_sep, plat);
    } else if (targ) {
        snprintf(out, cap, "%s%c%s", base, list_sep, targ);
    } else {
        snprintf(out, cap, "%s", base);
    }
    return out;
}

char *bh_coreclr_rewrite_tpa(
    const char *orig_tpa,
    const char *managed_dir_with_sep,
    const char *platform_dir,
    const char *target_dir,
    char path_sep,
    char list_sep,
    int case_insensitive,
    bh_path_exists_fn file_exists
)
{
    if (!orig_tpa) {
        return NULL;
    }
    size_t cap = strlen(orig_tpa) + 64;
    size_t used = 0;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }

    size_t mlen = managed_dir_with_sep ? strlen(managed_dir_with_sep) : 0;
    const char *p = orig_tpa;
    while (*p) {
        const char *sep = strchr(p, list_sep);
        size_t len = sep ? (size_t)(sep - p) : strlen(p);

        char entry[BH_MAX_PATH];
        char cand[BH_MAX_PATH];
        const char *chosen = NULL;

        if (mlen > 0 && len > mlen && len < sizeof(entry) && file_exists) {
            memcpy(entry, p, len);
            entry[len] = '\0';
            if (prefix_matches(entry, managed_dir_with_sep, mlen, case_insensitive)) {
                const char *file = entry + mlen;
                if (!bh_is_bcl_dll(file) && !strchr(file, '/') && !strchr(file, '\\')) {
                    if (platform_dir && platform_dir[0]) {
                        bh_join_path(cand, sizeof(cand), platform_dir, file, path_sep);
                        if (file_exists(cand)) {
                            chosen = cand;
                        }
                    }
                    if (!chosen && target_dir && target_dir[0]) {
                        bh_join_path(cand, sizeof(cand), target_dir, file, path_sep);
                        if (file_exists(cand)) {
                            chosen = cand;
                        }
                    }
                    if (chosen) {
                        bh_log("coreclr TPA: %s -> %s", entry, chosen);
                    }
                }
            }
        }

        const char *src = chosen ? chosen : p;
        size_t slen = chosen ? strlen(chosen) : len;
        if (used + slen + 2 > cap) {
            cap = (used + slen + 2) * 2;
            char *next = (char *)realloc(out, cap);
            if (!next) {
                free(out);
                return NULL;
            }
            out = next;
        }
        memcpy(out + used, src, slen);
        used += slen;
        if (sep) {
            out[used++] = list_sep;
        }
        p = sep ? sep + 1 : p + len;
    }
    out[used] = '\0';
    return out;
}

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
)
{
    static const char *const k_dirs[3] = {
        "Mods/.modtek/AssembliesShimmed",
        "Mods/.modtek/AssembliesInjected",
        "Mods/ModTek/AssembliesOverride"
    };

    if (!path || !managed_dir_with_sep || !game_dir || !file_exists || !out || out_cap == 0) {
        return 0;
    }
    size_t mlen = strlen(managed_dir_with_sep);
    if (mlen == 0 || !prefix_matches(path, managed_dir_with_sep, mlen, case_insensitive)) {
        return 0;
    }
    const char *file = path + mlen;
    if (!file[0] || bh_is_bcl_dll(file) || strchr(file, '/') || strchr(file, '\\')) {
        return 0;
    }
    if (!file_exists(path)) {
        return 0;
    }

    for (int i = 0; i < 3; i++) {
        char sub[BH_MAX_PATH];
        bh_join_path(sub, sizeof(sub), game_dir, k_dirs[i], path_sep);
        bh_join_path(out, out_cap, sub, file, path_sep);
        if (file_exists(out)) {
            bh_log("coreclr %s: %s -> %s", via ? via : "redirect", path, out);
            return 1;
        }
    }
    return 0;
}
