#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

/* Shared by inputvis, the CLI and the GUI so they always agree on paths. */
static inline const char *xdg_dir(const char *var, const char *home_suffix, const char *fallback) {
    const char *d = getenv(var);
    if (d && *d) return d;
    static char buf[512];
    const char *home = getenv("HOME");
    if (!home || !*home) return fallback;
    snprintf(buf, sizeof(buf), "%s%s", home, home_suffix);
    return buf;
}

static inline char *inputvis_config_path(void) {
    static char path[512];
    snprintf(path, sizeof(path), "%s/inputvis/config.ini", xdg_dir("XDG_CONFIG_HOME", "/.config", "."));
    return path;
}

/* Per-user socket; /tmp only when there is no runtime dir. */
static inline const char *inputvis_sock_path(void) {
    static char path[108]; /* sizeof(sun_path) */
    const char *d = getenv("XDG_RUNTIME_DIR");
    snprintf(path, sizeof(path), "%s/inputvis.sock", d && *d ? d : "/tmp");
    return path;
}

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
};

void config_read(const char *path, struct fenboard_config *cfg);
void config_write(const char *path, const struct fenboard_config *cfg);
const char *config_get(const struct fenboard_config *cfg, const char *key);
void config_set(struct fenboard_config *cfg, const char *key, const char *val);
