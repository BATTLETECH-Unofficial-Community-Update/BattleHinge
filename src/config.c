#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim_whitespace(char *s)
{
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

static int parse_bool(const char *v, int fallback)
{
    if (!v || !v[0]) {
        return fallback;
    }
    if (bh_strcasecmp(v, "true") == 0 || strcmp(v, "1") == 0 || bh_strcasecmp(v, "yes") == 0) {
        return 1;
    }
    if (bh_strcasecmp(v, "false") == 0 || strcmp(v, "0") == 0 || bh_strcasecmp(v, "no") == 0) {
        return 0;
    }
    return fallback;
}

int bh_strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) {
            return ca - cb;
        }
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int bh_strncasecmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb || ca == 0) {
            return ca - cb;
        }
    }
    return 0;
}

int bh_is_bcl_dll(const char *filename)
{
    if (!filename || !filename[0]) {
        return 0;
    }
    return bh_strcasecmp(filename, "System.dll") == 0
        || bh_strncasecmp(filename, "System.", 7) == 0
        || bh_strncasecmp(filename, "Microsoft.", 10) == 0
        || bh_strcasecmp(filename, "netstandard.dll") == 0
        || bh_strcasecmp(filename, "mscorlib.dll") == 0;
}

void bh_normalize_seps(char *path, char sep)
{
    if (!path) {
        return;
    }
    for (char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') {
            *p = sep;
        }
    }
}

int bh_is_absolute_path(const char *path)
{
    if (!path || !path[0]) {
        return 0;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return 1;
    }
    if (isalpha((unsigned char)path[0]) && path[1] == ':') {
        return 1;
    }
    return 0;
}

void bh_join_path(char *out, size_t out_cap, const char *a, const char *b, char sep)
{
    if (!out || out_cap == 0) {
        return;
    }
    if (!b || !b[0]) {
        snprintf(out, out_cap, "%s", a ? a : "");
        bh_normalize_seps(out, sep);
        return;
    }
    if (!a || !a[0] || bh_is_absolute_path(b)) {
        snprintf(out, out_cap, "%s", b);
        bh_normalize_seps(out, sep);
        return;
    }
    size_t alen = strlen(a);
    while (alen > 0 && (a[alen - 1] == '/' || a[alen - 1] == '\\')) {
        alen--;
    }
    while (*b == '/' || *b == '\\') {
        b++;
    }
    snprintf(out, out_cap, "%.*s%c%s", (int)alen, a, sep, b);
    bh_normalize_seps(out, sep);
}

void bh_config_defaults(bh_config *cfg)
{
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = 1;
    snprintf(cfg->target_assembly, sizeof(cfg->target_assembly), "%s", "Mods/ModTek/lib/ModTek.Preloader.dll");
    cfg->mono_dll_search_path[0] = '\0';
    cfg->mono_dll_search_path_fallback[0] = '\0';
    cfg->mono_debug_enabled = 0;
    snprintf(cfg->mono_debug_address, sizeof(cfg->mono_debug_address), "%s", "127.0.0.1:55555");
    cfg->mono_debug_suspend = 0;
    snprintf(cfg->coreclr_platform_subdir, sizeof(cfg->coreclr_platform_subdir), "%s", "coreclr10");
    cfg->assembly_path_rule_count = 0;
}

static void store_assembly_path_rule(bh_config *cfg, const char *key, const char *val)
{
    if (!cfg || !key || !key[0]) {
        return;
    }
    for (int i = 0; i < cfg->assembly_path_rule_count; i++) {
        if (bh_strcasecmp(cfg->assembly_path_rules[i].key, key) == 0) {
            snprintf(cfg->assembly_path_rules[i].value, sizeof(cfg->assembly_path_rules[i].value), "%s", val ? val : "");
            return;
        }
    }
    if (cfg->assembly_path_rule_count < BH_MAX_ASSEMBLY_PATH_RULES) {
        bh_assembly_path_rule *r = &cfg->assembly_path_rules[cfg->assembly_path_rule_count++];
        snprintf(r->key, sizeof(r->key), "%s", key);
        snprintf(r->value, sizeof(r->value), "%s", val ? val : "");
    }
}

int bh_config_load(const char *ini_path, bh_config *cfg)
{
    if (!cfg) {
        return 0;
    }
    bh_config_defaults(cfg);
    if (!ini_path || !ini_path[0]) {
        return 0;
    }

    FILE *f = fopen(ini_path, "r");
    if (!f) {
        return 0;
    }

    char section[64] = "";
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
            s += 3;
        }
        s = trim_whitespace(s);
        if (!s[0] || s[0] == '#' || s[0] == ';') {
            continue;
        }
        if (s[0] == '[') {
            char *end = strchr(s + 1, ']');
            if (end) {
                *end = '\0';
                snprintf(section, sizeof(section), "%s", trim_whitespace(s + 1));
            }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        char *key = trim_whitespace(s);
        char *val = trim_whitespace(eq + 1);

        if (bh_strcasecmp(section, "General") == 0) {
            if (bh_strcasecmp(key, "enabled") == 0) {
                cfg->enabled = parse_bool(val, cfg->enabled);
            } else if (bh_strcasecmp(key, "target_assembly") == 0 && val[0]) {
                snprintf(cfg->target_assembly, sizeof(cfg->target_assembly), "%s", val);
            }
        } else if (bh_strcasecmp(section, "UnityMono") == 0) {
            if (bh_strcasecmp(key, "dll_search_path_override") == 0) {
                snprintf(cfg->mono_dll_search_path, sizeof(cfg->mono_dll_search_path), "%s", val);
            } else if (bh_strcasecmp(key, "dll_search_path_fallback") == 0) {
                snprintf(cfg->mono_dll_search_path_fallback, sizeof(cfg->mono_dll_search_path_fallback), "%s", val);
            } else if (bh_strcasecmp(key, "debug_enabled") == 0) {
                cfg->mono_debug_enabled = parse_bool(val, cfg->mono_debug_enabled);
            } else if (bh_strcasecmp(key, "debug_address") == 0 && val[0]) {
                snprintf(cfg->mono_debug_address, sizeof(cfg->mono_debug_address), "%s", val);
            } else if (bh_strcasecmp(key, "debug_suspend") == 0) {
                cfg->mono_debug_suspend = parse_bool(val, cfg->mono_debug_suspend);
            }
        } else if (bh_strcasecmp(section, "CoreCLR") == 0) {
            if (bh_strcasecmp(key, "platform_lib_dir") == 0 && val[0]) {
                snprintf(cfg->coreclr_platform_subdir, sizeof(cfg->coreclr_platform_subdir), "%s", val);
            }
        } else if (bh_strcasecmp(section, "AssemblyPaths") == 0) {
            store_assembly_path_rule(cfg, key, val);
        }
    }

    fclose(f);
    return 1;
}

static int is_ascii_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static int is_ascii_lower(unsigned char c)
{
    return c >= 'a' && c <= 'z';
}

static int is_ascii_xdigit(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Matches \d{4,}\.\d{1,}\.\d+[a-z]\d+ at pos with digit boundaries. Returns end index or 0. */
static size_t match_unity_version_at(const unsigned char *buf, size_t len, size_t pos)
{
    if (pos > 0 && is_ascii_digit(buf[pos - 1])) {
        return 0;
    }
    size_t p = pos;
    size_t d1 = 0;
    while (p < len && is_ascii_digit(buf[p])) {
        p++;
        d1++;
    }
    if (d1 < 4 || p >= len || buf[p] != '.') {
        return 0;
    }
    p++;

    size_t d2 = 0;
    while (p < len && is_ascii_digit(buf[p])) {
        p++;
        d2++;
    }
    if (d2 < 1 || p >= len || buf[p] != '.') {
        return 0;
    }
    p++;

    size_t d3 = 0;
    while (p < len && is_ascii_digit(buf[p])) {
        p++;
        d3++;
    }
    if (d3 < 1 || p >= len || !is_ascii_lower(buf[p])) {
        return 0;
    }
    p++;

    size_t d4 = 0;
    while (p < len && is_ascii_digit(buf[p])) {
        p++;
        d4++;
    }
    if (d4 < 1) {
        return 0;
    }
    return p;
}

static int has_unity_hash_suffix(const unsigned char *buf, size_t len, size_t end)
{
    if (end + 13 > len || buf[end] != '_') {
        return 0;
    }
    for (size_t i = 1; i <= 12; i++) {
        if (!is_ascii_xdigit(buf[end + i])) {
            return 0;
        }
    }
    if (end + 13 < len && is_ascii_xdigit(buf[end + 13])) {
        return 0;
    }
    return 1;
}

static int detect_unity_version_span(
    const unsigned char *buf,
    size_t len,
    size_t scan_start,
    size_t scan_end,
    char *bare_out,
    size_t bare_cap,
    int *has_bare,
    char *out,
    size_t out_cap
)
{
    for (size_t pos = scan_start; pos < scan_end; pos++) {
        if (!is_ascii_digit(buf[pos])) {
            continue;
        }
        size_t end = match_unity_version_at(buf, len, pos);
        if (!end) {
            continue;
        }
        size_t vlen = end - pos;
        if (vlen >= 64) {
            continue;
        }
        if (has_unity_hash_suffix(buf, len, end)) {
            if (out && out_cap > 0) {
                size_t cpy = vlen < out_cap - 1 ? vlen : out_cap - 1;
                memcpy(out, buf + pos, cpy);
                out[cpy] = '\0';
            }
            return 2;
        }
        if (has_bare && !*has_bare && bare_out && bare_cap > 0) {
            size_t cpy = vlen < bare_cap - 1 ? vlen : bare_cap - 1;
            memcpy(bare_out, buf + pos, cpy);
            bare_out[cpy] = '\0';
            *has_bare = 1;
        }
        pos = end - 1;
    }
    return 0;
}

int bh_detect_unity_version_buffer(const unsigned char *buf, size_t len, char *out, size_t out_cap)
{
    if (!out || out_cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!buf || len == 0) {
        return 0;
    }
    char bare[64] = "";
    int has_bare = 0;
    int rc = detect_unity_version_span(buf, len, 0, len, bare, sizeof(bare), &has_bare, out, out_cap);
    if (rc == 2) {
        return 2;
    }
    if (has_bare) {
        snprintf(out, out_cap, "%s", bare);
        return 1;
    }
    return 0;
}

int bh_detect_unity_version_stream(FILE *f, char *out, size_t out_cap)
{
    if (!out || out_cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!f) {
        return 0;
    }

    enum { CHUNK_SIZE = 65536, OVERLAP = 128, GUARD = 64 };
    unsigned char *buf = (unsigned char *)malloc(CHUNK_SIZE + OVERLAP);
    if (!buf) {
        return 0;
    }

    char bare[64] = "";
    int has_bare = 0;
    size_t carry = 0;
    int result = 0;

    for (;;) {
        size_t nread = fread(buf + carry, 1, CHUNK_SIZE, f);
        size_t total = carry + nread;
        size_t scan_start = carry > 0 ? (OVERLAP - GUARD) : 0;
        int at_eof = (nread < CHUNK_SIZE);
        size_t scan_end = at_eof ? total : (total > GUARD ? total - GUARD : 0);

        if (scan_end > scan_start) {
            int rc = detect_unity_version_span(buf, total, scan_start, scan_end, bare, sizeof(bare), &has_bare, out, out_cap);
            if (rc == 2) {
                result = 2;
                break;
            }
        }

        if (at_eof) {
            break;
        }
        if (total >= OVERLAP) {
            memmove(buf, buf + total - OVERLAP, OVERLAP);
            carry = OVERLAP;
        } else {
            carry = total;
        }
    }

    free(buf);
    if (result == 2) {
        return 2;
    }
    if (has_bare) {
        snprintf(out, out_cap, "%s", bare);
        return 1;
    }
    return 0;
}

int bh_detect_unity_version_file(const char *path, char *out, size_t out_cap)
{
    if (!out || out_cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!path || !path[0]) {
        return 0;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    int rc = bh_detect_unity_version_stream(f, out, out_cap);
    fclose(f);
    return rc;
}

static const bh_assembly_path_rule *find_assembly_path_rule(
    const bh_config *cfg,
    const char *prefix,
    size_t prefix_len,
    const char *mode
)
{
    if (!cfg || (!prefix && prefix_len != 0) || !mode || !mode[0]) {
        return NULL;
    }
    char full_key[96];
    if (prefix_len + (prefix_len ? 1 : 0) + strlen(mode) >= sizeof(full_key)) {
        return NULL;
    }
    if (prefix_len) {
        snprintf(full_key, sizeof(full_key), "%.*s.%s", (int)prefix_len, prefix, mode);
    } else {
        snprintf(full_key, sizeof(full_key), "%s", mode);
    }
    for (int i = 0; i < cfg->assembly_path_rule_count; i++) {
        if (bh_strcasecmp(cfg->assembly_path_rules[i].key, full_key) == 0) {
            return &cfg->assembly_path_rules[i];
        }
    }
    return NULL;
}

int bh_config_resolve_assembly_paths(
    const bh_config *cfg,
    const char *unity_version,
    const char *mode,
    char *out,
    size_t out_cap
)
{
    if (!out || out_cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!cfg || !mode || !mode[0]) {
        return 0;
    }

    const bh_assembly_path_rule *rule = NULL;
    if (unity_version && unity_version[0]) {
        const char *dot1 = strchr(unity_version, '.');
        const char *dot2 = dot1 ? strchr(dot1 + 1, '.') : NULL;
        size_t full_len = strlen(unity_version);
        size_t major_len = dot1 ? (size_t)(dot1 - unity_version) : full_len;

        if (dot2) {
            rule = find_assembly_path_rule(cfg, unity_version, full_len, mode);
            if (!rule) {
                rule = find_assembly_path_rule(cfg, unity_version, (size_t)(dot2 - unity_version), mode);
            }
        }
        if (!rule) {
            rule = find_assembly_path_rule(cfg, unity_version, major_len, mode);
        }
    }
    if (!rule) {
        rule = find_assembly_path_rule(cfg, NULL, 0, mode);
    }
    if (!rule) {
        return 0;
    }
    snprintf(out, out_cap, "%s", rule->value);
    return 1;
}

static void trim_trailing_dir_seps(char *path)
{
    if (!path) {
        return;
    }
    size_t len = strlen(path);
    while (len > 1 && (path[len - 1] == '/' || path[len - 1] == '\\')) {
        if (len == 3 && isalpha((unsigned char)path[0]) && path[1] == ':') {
            break;
        }
        path[--len] = '\0';
    }
}

void bh_resolve_path_list(
    const char *csv_paths,
    const char *base_dir,
    char path_sep,
    char list_sep,
    bh_resolve_single_path_fn custom_resolver,
    char *out,
    size_t out_cap
)
{
    if (!out || out_cap == 0) {
        return;
    }
    out[0] = '\0';
    if (!csv_paths || !csv_paths[0]) {
        return;
    }

    size_t used = 0;
    const char *p = csv_paths;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t raw_len = comma ? (size_t)(comma - p) : strlen(p);

        char seg[BH_MAX_PATH];
        size_t cpy = raw_len < sizeof(seg) - 1 ? raw_len : sizeof(seg) - 1;
        memcpy(seg, p, cpy);
        seg[cpy] = '\0';
        char *trimmed = trim_whitespace(seg);

        if (trimmed[0]) {
            char resolved[BH_MAX_PATH];
            resolved[0] = '\0';
            if (custom_resolver) {
                custom_resolver(trimmed, resolved, sizeof(resolved));
            } else {
                bh_join_path(resolved, sizeof(resolved), base_dir, trimmed, path_sep);
                trim_trailing_dir_seps(resolved);
            }
            if (resolved[0]) {
                size_t rlen = strlen(resolved);
                size_t need = (used > 0 ? 1 : 0) + rlen;
                if (used + need < out_cap) {
                    if (used > 0) {
                        out[used++] = list_sep;
                    }
                    memcpy(out + used, resolved, rlen);
                    used += rlen;
                    out[used] = '\0';
                }
            }
        }

        p = comma ? comma + 1 : p + raw_len;
    }
}

static int paths_equal(const char *a, const char *b, int case_insensitive)
{
    return case_insensitive ? (bh_strcasecmp(a, b) == 0) : (strcmp(a, b) == 0);
}

void bh_resolve_effective_paths(
    const bh_config *cfg,
    const char *unity_version,
    const char *game_dir,
    const char *platform_dir,
    const char *target_dir,
    char path_sep,
    char list_sep,
    int case_insensitive,
    bh_resolve_single_path_fn custom_resolver,
    bh_effective_paths *out
)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!cfg) {
        return;
    }

    char raw[BH_MAX_PATH_LIST];
    out->override_from_assembly_paths = bh_config_resolve_assembly_paths(cfg, unity_version, "override", raw, sizeof(raw));
    if (out->override_from_assembly_paths) {
        bh_resolve_path_list(raw, game_dir, path_sep, list_sep, custom_resolver, out->mono_override, sizeof(out->mono_override));
        snprintf(out->coreclr_override, sizeof(out->coreclr_override), "%s", out->mono_override);
    } else {
        bh_resolve_path_list(cfg->mono_dll_search_path, game_dir, path_sep, list_sep, custom_resolver, out->mono_override, sizeof(out->mono_override));
        if (platform_dir && platform_dir[0] && target_dir && target_dir[0] && !paths_equal(platform_dir, target_dir, case_insensitive)) {
            size_t plen = strlen(platform_dir);
            size_t tlen = strlen(target_dir);
            if (plen + 1 + tlen < sizeof(out->coreclr_override)) {
                memcpy(out->coreclr_override, platform_dir, plen);
                out->coreclr_override[plen] = list_sep;
                memcpy(out->coreclr_override + plen + 1, target_dir, tlen + 1);
            } else {
                snprintf(out->coreclr_override, sizeof(out->coreclr_override), "%s", platform_dir);
            }
        } else if (platform_dir && platform_dir[0]) {
            snprintf(out->coreclr_override, sizeof(out->coreclr_override), "%s", platform_dir);
        } else if (target_dir && target_dir[0]) {
            snprintf(out->coreclr_override, sizeof(out->coreclr_override), "%s", target_dir);
        }
    }

    out->fallback_from_assembly_paths = bh_config_resolve_assembly_paths(cfg, unity_version, "fallback", raw, sizeof(raw));
    if (out->fallback_from_assembly_paths) {
        bh_resolve_path_list(raw, game_dir, path_sep, list_sep, custom_resolver, out->mono_fallback, sizeof(out->mono_fallback));
        snprintf(out->coreclr_fallback, sizeof(out->coreclr_fallback), "%s", out->mono_fallback);
    } else {
        bh_resolve_path_list(cfg->mono_dll_search_path_fallback, game_dir, path_sep, list_sep, custom_resolver, out->mono_fallback, sizeof(out->mono_fallback));
    }
}

static int has_parent_segment(const char *path, char path_sep)
{
    const char *p = path;
    while (*p) {
        const char *sep = strchr(p, path_sep);
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len == 2 && p[0] == '.' && p[1] == '.') {
            return 1;
        }
        p = sep ? sep + 1 : p + len;
    }
    return 0;
}

static int list_contains_entry(const char *list, const char *entry, char list_sep, int case_insensitive)
{
    size_t elen = strlen(entry);
    const char *p = list;
    while (*p) {
        const char *sep = strchr(p, list_sep);
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len == elen && (case_insensitive ? bh_strncasecmp(p, entry, len) == 0 : strncmp(p, entry, len) == 0)) {
            return 1;
        }
        p = sep ? sep + 1 : p + len;
    }
    return 0;
}

static void append_relative_entry(
    char *out,
    size_t out_cap,
    size_t *used,
    const char *norm_game,
    size_t glen,
    const char *raw,
    size_t raw_len,
    char path_sep,
    char list_sep,
    int case_insensitive
)
{
    if (!raw || raw_len == 0 || raw_len >= BH_MAX_PATH) {
        return;
    }
    char cand[BH_MAX_PATH];
    memcpy(cand, raw, raw_len);
    cand[raw_len] = '\0';
    bh_normalize_seps(cand, path_sep);
    trim_trailing_dir_seps(cand);

    const char *rel = NULL;
    if (bh_is_absolute_path(cand)) {
        if (glen == 0) {
            return;
        }
        size_t clen = strlen(cand);
        if (clen < glen) {
            return;
        }
        int prefix_ok = case_insensitive ? (bh_strncasecmp(cand, norm_game, glen) == 0) : (strncmp(cand, norm_game, glen) == 0);
        if (!prefix_ok) {
            return;
        }
        if (clen == glen) {
            rel = ".";
        } else if (glen == 1 && norm_game[0] == path_sep) {
            rel = cand + 1;
        } else if (cand[glen] == path_sep) {
            rel = cand + glen + 1;
        } else {
            return;
        }
    } else {
        rel = cand;
        while (rel[0] == '.' && rel[1] == path_sep) {
            rel += 2;
        }
    }

    while (*rel == path_sep) {
        rel++;
    }
    if (!rel[0] || has_parent_segment(rel, path_sep)) {
        return;
    }
    if (list_contains_entry(out, rel, list_sep, case_insensitive)) {
        return;
    }

    size_t rlen = strlen(rel);
    size_t need = (*used > 0 ? 1 : 0) + rlen;
    if (*used + need < out_cap) {
        if (*used > 0) {
            out[(*used)++] = list_sep;
        }
        memcpy(out + *used, rel, rlen);
        *used += rlen;
        out[*used] = '\0';
    }
}

static void append_relative_list(
    char *out,
    size_t out_cap,
    size_t *used,
    const char *norm_game,
    size_t glen,
    const char *list,
    int is_null_sep,
    char path_sep,
    char list_sep,
    int case_insensitive
)
{
    if (!list || !list[0]) {
        return;
    }
    if (is_null_sep) {
        for (const char *p = list; *p; p += strlen(p) + 1) {
            append_relative_entry(out, out_cap, used, norm_game, glen, p, strlen(p), path_sep, list_sep, case_insensitive);
        }
        return;
    }
    const char *p = list;
    while (*p) {
        const char *sep = strchr(p, list_sep);
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        append_relative_entry(out, out_cap, used, norm_game, glen, p, len, path_sep, list_sep, case_insensitive);
        p = sep ? sep + 1 : p + len;
    }
}

void bh_build_relative_search_paths(
    const char *game_dir,
    const char *override_dirs,
    const char *orig_paths,
    int orig_is_null_sep,
    const char *fallback_dirs,
    char path_sep,
    char list_sep,
    int case_insensitive,
    char *out,
    size_t out_cap
)
{
    if (!out || out_cap == 0) {
        return;
    }
    out[0] = '\0';

    char norm_game[BH_MAX_PATH] = "";
    if (game_dir && game_dir[0]) {
        snprintf(norm_game, sizeof(norm_game), "%s", game_dir);
        bh_normalize_seps(norm_game, path_sep);
        trim_trailing_dir_seps(norm_game);
    }
    size_t glen = strlen(norm_game);
    size_t used = 0;

    append_relative_list(out, out_cap, &used, norm_game, glen, override_dirs, 0, path_sep, list_sep, case_insensitive);
    append_relative_list(out, out_cap, &used, norm_game, glen, orig_paths, orig_is_null_sep, path_sep, list_sep, case_insensitive);
    append_relative_list(out, out_cap, &used, norm_game, glen, fallback_dirs, 0, path_sep, list_sep, case_insensitive);
}
