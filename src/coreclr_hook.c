#include "coreclr_hook.h"
#include "config.h"
#include "log.h"

#include <stdlib.h>
#include <string.h>

static int path_eq_no_trailing_sep(const char *a, size_t alen, const char *b, size_t blen, int case_insensitive)
{
    while (alen > 1 && (a[alen - 1] == '/' || a[alen - 1] == '\\')) {
        alen--;
    }
    while (blen > 1 && (b[blen - 1] == '/' || b[blen - 1] == '\\')) {
        blen--;
    }
    if (alen != blen) {
        return 0;
    }
    if (case_insensitive) {
        return bh_strncasecmp(a, b, alen) == 0;
    }
    return strncmp(a, b, alen) == 0;
}

static int path_list_contains(const char *list, const char *needle, char list_sep, int case_insensitive)
{
    if (!list || !list[0] || !needle || !needle[0]) {
        return 0;
    }
    size_t nlen = strlen(needle);
    const char *p = list;
    while (*p) {
        const char *sep = strchr(p, list_sep);
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len > 0 && path_eq_no_trailing_sep(p, len, needle, nlen, case_insensitive)) {
            return 1;
        }
        p = sep ? sep + 1 : p + len;
    }
    return 0;
}

static void append_list_segment(char *out, size_t *used, const char *seg, char list_sep)
{
    if (!seg || !seg[0]) {
        return;
    }
    if (*used > 0) {
        out[(*used)++] = list_sep;
    }
    size_t slen = strlen(seg);
    memcpy(out + *used, seg, slen);
    *used += slen;
}

char *bh_coreclr_rewrite_app_paths(
    const char *orig_app_paths,
    const char *override_dirs,
    const char *fallback_dirs,
    const char *target_dir,
    char list_sep,
    int case_insensitive
)
{
    const char *ovr = (override_dirs && override_dirs[0]) ? override_dirs : NULL;
    const char *base = (orig_app_paths && orig_app_paths[0]) ? orig_app_paths : NULL;
    const char *fb = (fallback_dirs && fallback_dirs[0]) ? fallback_dirs : NULL;
    const char *targ = NULL;

    if (target_dir && target_dir[0]
        && !path_list_contains(ovr, target_dir, list_sep, case_insensitive)
        && !path_list_contains(base, target_dir, list_sep, case_insensitive)
        && !path_list_contains(fb, target_dir, list_sep, case_insensitive)) {
        targ = target_dir;
    }

    size_t cap = (ovr ? strlen(ovr) + 1 : 0)
               + (base ? strlen(base) + 1 : 0)
               + (fb ? strlen(fb) + 1 : 0)
               + (targ ? strlen(targ) + 1 : 0)
               + 4;
    char *out = (char *)malloc(cap);
    if (!out) {
        return NULL;
    }

    size_t used = 0;
    append_list_segment(out, &used, ovr, list_sep);
    append_list_segment(out, &used, base, list_sep);
    append_list_segment(out, &used, fb, list_sep);
    append_list_segment(out, &used, targ, list_sep);
    out[used] = '\0';
    return out;
}

char *bh_coreclr_filter_tpa(const char *orig_tpa, const char *const *allowlist, size_t allowlist_count, char path_sep, char list_sep, int case_insensitive)
{
    if (!orig_tpa) {
        bh_log("coreclr TPA: null value; preserving original");
        return NULL;
    }
    char *out = (char *)malloc(strlen(orig_tpa) + 1);
    if (!out) {
        bh_log("coreclr TPA: allocation failed; preserving original");
        return NULL;
    }
    size_t used = 0;
    const char *p = orig_tpa;
    while (*p) {
        const char *sep = strchr(p, list_sep);
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        const char *file = p;
        for (size_t i = 0; i < len; i++) {
            if (p[i] == path_sep || (path_sep == '\\' && p[i] == '/')) {
                file = p + i + 1;
            }
        }
        size_t file_len = len - (size_t)(file - p);
        for (size_t i = 0; allowlist && i < allowlist_count; i++) {
            const char *name = allowlist[i];
            if (name && file_len && strlen(name) == file_len
                && (case_insensitive ? bh_strncasecmp(file, name, file_len) == 0 : strncmp(file, name, file_len) == 0)) {
                if (used) {
                    out[used++] = list_sep;
                }
                memcpy(out + used, p, len);
                used += len;
                break;
            }
        }
        p = sep ? sep + 1 : p + len;
    }
    out[used] = '\0';
    if (!used && orig_tpa[0]) {
        bh_log("coreclr TPA: no allowlisted entries found; filtered list is empty");
    }
    return out;
}
