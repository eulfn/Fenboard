#pragma once
#include <stdbool.h>

#define MAX_CONFIG_KEYS 64
#define KEY_LEN 64
#define VAL_LEN 128

struct config_entry {
    char key[KEY_LEN];
    char val[VAL_LEN];
};

struct fenboard_config {
    struct config_entry entries[MAX_CONFIG_KEYS];
    int num_entries;
    
    char keys_list[16][VAL_LEN];
    int num_keys;
};

void config_read(const char *path, struct fenboard_config *cfg);
void config_write(const char *path, const struct fenboard_config *cfg);
const char *config_get(const struct fenboard_config *cfg, const char *key);
void config_set(struct fenboard_config *cfg, const char *key, const char *val);
void config_clear_keys(struct fenboard_config *cfg);
void config_add_key(struct fenboard_config *cfg, const char *val);
