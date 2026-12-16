/*
 * Starts a real CoreCLR the way a Unity player does (dlopen, then coreclr_initialize through dlsym, with an explicit
 * TRUSTED_PLATFORM_ASSEMBLIES list), then reports which copy of Assembly-CSharp the runtime loaded.
 *
 * usage: host <runtime dir> <libcoreclr path> <managed dir>
 */
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*initialize_fn)(const char *, const char *, int, const char **, const char **, void **, unsigned int *);
typedef int (*create_delegate_fn)(void *, unsigned int, const char *, const char *, const char *, void **);
typedef int (*which_fn)(void);

static char g_tpa[1 << 17];

static void append_tpa(const char *dir, const char *name)
{
    size_t len = strlen(g_tpa);
    snprintf(g_tpa + len, sizeof(g_tpa) - len, "%s%s/%s", len ? ":" : "", dir, name);
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s <runtime dir> <libcoreclr> <managed dir>\n", argv[0]);
        return 2;
    }

    DIR *dir = opendir(argv[1]);
    if (!dir) {
        perror(argv[1]);
        return 1;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        size_t n = strlen(entry->d_name);
        if (n > 4 && strcmp(entry->d_name + n - 4, ".dll") == 0) {
            append_tpa(argv[1], entry->d_name);
        }
    }
    closedir(dir);
    append_tpa(argv[3], "Assembly-CSharp.dll");

    void *runtime = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    if (!runtime) {
        fprintf(stderr, "dlopen: %s\n", dlerror());
        return 1;
    }
    union {
        void *ptr;
        initialize_fn fn;
    } initialize;
    union {
        void *ptr;
        create_delegate_fn fn;
    } create_delegate;
    initialize.ptr = dlsym(runtime, "coreclr_initialize");
    create_delegate.ptr = dlsym(runtime, "coreclr_create_delegate");
    if (!initialize.ptr || !create_delegate.ptr) {
        fprintf(stderr, "missing coreclr hosting exports\n");
        return 1;
    }

    const char *keys[] = {"TRUSTED_PLATFORM_ASSEMBLIES", "APP_PATHS"};
    const char *values[] = {g_tpa, argv[3]};
    void *host = NULL;
    unsigned int domain = 0;
    int rc = initialize.fn(argv[0], "bh-probe", 2, keys, values, &host, &domain);
    if (rc < 0) {
        fprintf(stderr, "coreclr_initialize rc=0x%08x\n", (unsigned int)rc);
        return 1;
    }

    union {
        void *ptr;
        which_fn fn;
    } which;
    which.ptr = NULL;
    rc = create_delegate.fn(host, domain, "BhProbe", "BhProbe.Probe", "Which", &which.ptr);
    if (rc < 0 || !which.ptr) {
        fprintf(stderr, "coreclr_create_delegate rc=0x%08x\n", (unsigned int)rc);
        return 1;
    }

    int seen = which.fn();
    printf("loaded=%s\n", seen == 1 ? "ORIG" : seen == 2 ? "SHIMMED" : "UNKNOWN");
    return 0;
}
