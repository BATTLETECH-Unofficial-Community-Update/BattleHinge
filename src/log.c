#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char g_log_path[1024];

void bh_log_init(const char *path)
{
    if (!path || !path[0]) {
        g_log_path[0] = '\0';
        return;
    }
    snprintf(g_log_path, sizeof(g_log_path), "%s", path);
    FILE *f = fopen(g_log_path, "w");
    if (f) {
        fclose(f);
    }
}

void bh_log(const char *fmt, ...)
{
    if (!g_log_path[0] || !fmt) {
        return;
    }
    FILE *f = fopen(g_log_path, "a");
    if (!f) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}
