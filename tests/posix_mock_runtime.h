#ifndef BH_POSIX_MOCK_RUNTIME_H
#define BH_POSIX_MOCK_RUNTIME_H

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
    char app_paths[2048];
    char tpa[4096];
    char delegate_assembly[256];
    char delegate_type[256];
    char delegate_method[256];
    char env_search_paths[1024];
} bh_mock_state;

typedef const bh_mock_state *(*bh_mock_get_state_fn)(void);

#endif
