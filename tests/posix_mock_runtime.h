#ifndef BH_POSIX_MOCK_RUNTIME_H
#define BH_POSIX_MOCK_RUNTIME_H

#include <stddef.h>

typedef struct bh_mock_state {
    int mono_start_calls;
    int coreclr_start_calls;
    int debug_format;
    int thread_main_set;
    int config_parsed;
    char domain_base_dir[1024];
    char domain_config_file[1024];
    char mono_assemblies_path[2048];
    char debug_opt[512];
    char opened_assembly[1024];
    char mono_namespace[256];
    char mono_class[256];
    char mono_method[256];
    char app_paths[2048];
    char tpa[4096];
    char delegate_assembly[256];
    char delegate_type[256];
    char delegate_method[256];
    char start_opened_text[64];
} bh_mock_state;

typedef const bh_mock_state *(*bh_mock_get_state_fn)(void);
/* Opens a file from inside the mock runtime, as coreclr's own assembly opens do. */
typedef int (*bh_mock_read_file_fn)(const char *path, char *buf, size_t cap, int use_open64);

#endif
