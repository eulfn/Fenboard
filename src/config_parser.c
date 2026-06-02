#include "config_parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>
#include <libgen.h>

static char *trim_whitespace(char *str) {
    while(isspace((unsigned char)*str)) str++;
    if(*str == 0) return str;
    char *end = str + strlen(str) - 1;
    while(end > str && isspace((unsigned char)*end)) end--;
    end[1] = '\0';
    return str;
}

void config_read(const char *path, struct fenboard_config *cfg) {
    cfg->num_entries = 0;
    cfg->num_keys = 0;
    
    FILE *f = fopen(path, "r");
    if (!f) return;
    
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *trimmed = trim_whitespace(line);
        if (trimmed[0] == '#' || trimmed[0] == '\0') continue;
        
        char *eq = strchr(trimmed, '=');
        if (!eq) continue;
        
        *eq = '\0';
        char *key = trim_whitespace(trimmed);
        char *val = trim_whitespace(eq + 1);
        
        if (strcmp(key, "key") == 0) {
            if (cfg->num_keys < 16) {
                strncpy(cfg->keys_list[cfg->num_keys], val, VAL_LEN - 1);
                cfg->keys_list[cfg->num_keys][VAL_LEN - 1] = '\0';
                cfg->num_keys++;
            }
        } else {
            config_set(cfg, key, val);
        }
    }
    fclose(f);
}

const char *config_get(const struct fenboard_config *cfg, const char *key) {
    for (int i = 0; i < cfg->num_entries; i++) {
        if (strcmp(cfg->entries[i].key, key) == 0) {
            return cfg->entries[i].val;
        }
    }
    return NULL;
}

void config_set(struct fenboard_config *cfg, const char *key, const char *val) {
    for (int i = 0; i < cfg->num_entries; i++) {
        if (strcmp(cfg->entries[i].key, key) == 0) {
            strncpy(cfg->entries[i].val, val, VAL_LEN - 1);
            cfg->entries[i].val[VAL_LEN - 1] = '\0';
            return;
        }
    }
    if (cfg->num_entries < MAX_CONFIG_KEYS) {
        strncpy(cfg->entries[cfg->num_entries].key, key, KEY_LEN - 1);
        cfg->entries[cfg->num_entries].key[KEY_LEN - 1] = '\0';
        strncpy(cfg->entries[cfg->num_entries].val, val, VAL_LEN - 1);
        cfg->entries[cfg->num_entries].val[VAL_LEN - 1] = '\0';
        cfg->num_entries++;
    }
}

void config_clear_keys(struct fenboard_config *cfg) {
    cfg->num_keys = 0;
}

void config_add_key(struct fenboard_config *cfg, const char *val) {
    if (cfg->num_keys < 16) {
        strncpy(cfg->keys_list[cfg->num_keys], val, VAL_LEN - 1);
        cfg->keys_list[cfg->num_keys][VAL_LEN - 1] = '\0';
        cfg->num_keys++;
    }
}

void config_write(const char *path, const struct fenboard_config *cfg) {
    char tmp_path[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    
    char path_copy[512];
    strncpy(path_copy, path, sizeof(path_copy));
    char *dir = dirname(path_copy);
    
    // Simple mkdir -p for the parent dir if it doesn't exist
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "mkdir -p \"%s\"", dir);
    system(cmd);
    
    FILE *in = fopen(path, "r");
    FILE *out = fopen(tmp_path, "w");
    if (!out) {
        if (in) fclose(in);
        return;
    }
    
    bool written[MAX_CONFIG_KEYS] = {false};
    
    if (in) {
        char line[256];
        while (fgets(line, sizeof(line), in)) {
            char line_copy[256];
            strncpy(line_copy, line, sizeof(line_copy));
            char *trimmed = trim_whitespace(line_copy);
            
            if (trimmed[0] == '#' || trimmed[0] == '\0') {
                fputs(line, out);
                continue;
            }
            
            char *eq = strchr(trimmed, '=');
            if (!eq) {
                fputs(line, out);
                continue;
            }
            
            *eq = '\0';
            char *key = trim_whitespace(trimmed);
            
            if (strcmp(key, "key") == 0) {
                continue; // Skip key lines, we rewrite them at the end
            }
            
            const char *val = config_get(cfg, key);
            if (val) {
                fprintf(out, "%s = %s\n", key, val);
                for (int i = 0; i < cfg->num_entries; i++) {
                    if (strcmp(cfg->entries[i].key, key) == 0) {
                        written[i] = true;
                        break;
                    }
                }
            } else {
                fputs(line, out);
            }
        }
        fclose(in);
    }
    
    for (int i = 0; i < cfg->num_entries; i++) {
        if (!written[i]) {
            fprintf(out, "%s = %s\n", cfg->entries[i].key, cfg->entries[i].val);
        }
    }
    
    if (cfg->num_keys > 0) {
        fprintf(out, "\n");
        for (int i = 0; i < cfg->num_keys; i++) {
            fprintf(out, "key = %s\n", cfg->keys_list[i]);
        }
    }
    
    fclose(out);
    rename(tmp_path, path);
}
