#include "coreclr_hook.h"
#include "config.h"
#include "log.h"

#include <ctype.h>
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

static int tpa_entry_allowed(const char *file, size_t file_len, const char *allowlist_csv, int case_insensitive)
{
    if (!file_len || !allowlist_csv || !allowlist_csv[0]) {
        return 0;
    }
    const char *p = allowlist_csv;
    while (*p) {
        const char *comma = strchr(p, ',');
        const char *start = p;
        const char *end = comma ? comma : p + strlen(p);
        while (start < end && isspace((unsigned char)*start)) {
            start++;
        }
        while (end > start && isspace((unsigned char)end[-1])) {
            end--;
        }
        size_t name_len = (size_t)(end - start);
        if (name_len > 0) {
            int wildcard = start[name_len - 1] == '*';
            size_t match_len = wildcard ? name_len - 1 : name_len;
            int matched = wildcard ? file_len >= match_len : file_len == match_len;
            if (matched) {
                matched = case_insensitive
                    ? bh_strncasecmp(file, start, match_len) == 0
                    : strncmp(file, start, match_len) == 0;
            }
            if (matched) {
                return 1;
            }
        }
        p = comma ? comma + 1 : end;
    }
    return 0;
}

char *bh_coreclr_build_tpa(
    const char *orig_tpa,
    const char *allowlist_csv,
    const char *target_abs_path,
    char path_sep,
    char list_sep,
    int case_insensitive
)
{
    if (!orig_tpa) {
        bh_log("coreclr TPA: null value; preserving original");
        return NULL;
    }
    size_t target_len = target_abs_path ? strlen(target_abs_path) : 0;
    char *out = (char *)malloc(strlen(orig_tpa) + target_len + 2);
    if (!out) {
        bh_log("coreclr TPA: allocation failed; preserving original");
        return NULL;
    }
    out[0] = '\0';
    size_t used = 0;
    size_t matched_count = 0;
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
        if (tpa_entry_allowed(file, len - (size_t)(file - p), allowlist_csv, case_insensitive)) {
            matched_count++;
            if (used) {
                out[used++] = list_sep;
            }
            memcpy(out + used, p, len);
            used += len;
        }
        p = sep ? sep + 1 : p + len;
    }
    out[used] = '\0';
    if (matched_count == 0 && orig_tpa[0]) {
        bh_log("coreclr TPA: no allowlisted entries found; filtered list is empty");
    }
    if (target_abs_path && target_abs_path[0]
        && !path_list_contains(out, target_abs_path, list_sep, case_insensitive)) {
        if (used) {
            out[used++] = list_sep;
        }
        memcpy(out + used, target_abs_path, target_len);
        used += target_len;
    }
    out[used] = '\0';
    return out;
}
