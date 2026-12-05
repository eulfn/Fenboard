/* inputvis — Zero-bloat Wayland input overlay */
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <math.h>
#include <ctype.h>

#include <cairo/cairo.h>
#include <libinput.h>
#include <libudev.h>
#include <wayland-client.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "src/config_parser.h"
#include "src/match_timer.h"
#include "src/gamepad.h"
#include <linux/input.h>
#include <sys/ioctl.h>

/* ── Constants & Configuration ─────────────────────────────── */
#define MAX_KEYS 768

struct key_state {
    uint64_t last_press_usec;
    uint64_t last_release_usec;
};

static double target_kb_ox = 0;
static double target_kb_oy = 0;
static double target_m_ox = 0;
static double target_m_oy = 0;
static double target_c_ox = 0;
static double target_c_oy = 0;

static void reconfigure_layout(void);

enum { CTRL_OFF, CTRL_AUTO, CTRL_ON };

/* ── Utility ──────────────────────────────────────────────── */
struct key_config {
    char label[32];
    uint32_t scancode;
    double x, y, w, h;
};

struct app_config {
    char font[64];
    double font_size;
    double scale;
    uint64_t time_threshold;

    double color_active[4];
    double color_outline[4];
    double color_text[4];
    double color_bg[4];

    int width;
    int height;

    uint32_t anchor;
    int margin_top;
    int margin_right;
    int margin_bottom;
    int margin_left;

    struct key_config keys[MAX_KEYS];
    int num_keys;

    double mouse_offset_x;
    double mouse_offset_y;
    double mouse_scale;

    bool keyboard_enabled;
    bool mouse_enabled;
    bool layout_swap;

    /* gamepad component: CTRL_AUTO shows it only while a pad is connected */
    int controller_mode;
    double controller_scale;
    double controller_offset_x;
    double controller_offset_y;
    bool controller_swap_xy;   /* for pads that follow the spec (PlayStation/Nintendo drivers) */

    /* match timer panel: its own surface, top-center + offsets */
    bool timer_enabled;
    int timer_offset_x;
    int timer_offset_y;
    double timer_scale;
    double timer_font_size;   /* <= 4 means "use font_size" */

    char layout_mode[16];
    double keyboard_offset_x;
    double keyboard_offset_y;

    /* Cached auto-mode layout values (avoids disk re-read on mode switch) */
    uint32_t auto_anchor;
    int auto_margin_top;
    int auto_margin_right;
    int auto_margin_bottom;
    int auto_margin_left;
};

static struct app_config config;

static void parse_hex_color(const char *hex, double out[4]) {
    if (hex[0] == '#') hex++;
    if (strlen(hex) == 8) {
        unsigned int r, g, b, a;
        if (sscanf(hex, "%02x%02x%02x%02x", &r, &g, &b, &a) == 4) {
            out[0] = r / 255.0; out[1] = g / 255.0;
            out[2] = b / 255.0; out[3] = a / 255.0;
        }
    }
}

static int parse_controller_mode(const char *v) {
    if (strcmp(v, "on") == 0 || strcmp(v, "true") == 0) return CTRL_ON;
    if (strcmp(v, "off") == 0 || strcmp(v, "false") == 0) return CTRL_OFF;
    return CTRL_AUTO;
}

static char* trim_whitespace(char *str) {
    char *end;
    while(isspace((unsigned char)*str)) str++;
    if(*str == 0) return str;
    end = str + strlen(str) - 1;
    while(end > str && isspace((unsigned char)*end)) end--;
    end[1] = '\0';
    return str;
}

static void load_config(const char *path) {
    /* Set defaults */
    strncpy(config.font, "Inter", sizeof(config.font)-1);
    config.font_size = 16.0;
    config.scale = 1.3;
    config.time_threshold = 50000;
    parse_hex_color("fde047dd", config.color_active);
    parse_hex_color("99999999", config.color_outline);
    parse_hex_color("ffffffff", config.color_text);
    parse_hex_color("00000000", config.color_bg);
    config.width = 350;
    config.height = 200;
    config.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    config.margin_top = 0;
    config.margin_right = 0;
    config.margin_bottom = 18;
    config.margin_left = 38;
    config.mouse_offset_x = 214.0;
    config.mouse_offset_y = 48.0;
    config.mouse_scale = 1.3;
    config.keyboard_enabled = true;
    config.mouse_enabled = true;
    config.layout_swap = false;
    config.controller_mode = CTRL_AUTO;
    config.controller_scale = 1.3;
    config.controller_offset_x = 0;
    config.controller_offset_y = 260;
    config.timer_enabled = true;
    config.timer_offset_x = 0;
    config.timer_offset_y = 18;
    config.timer_scale = 1.0;
    config.timer_font_size = 0;
    strncpy(config.layout_mode, "auto", sizeof(config.layout_mode)-1);
    config.keyboard_offset_x = 0;
    config.keyboard_offset_y = 0;

    struct key_config defs[] = {
        {"W", 17, 76, 10, 60, 60},
        {"A", 30, 10, 76, 60, 60},
        {"S", 31, 76, 76, 60, 60},
        {"D", 32, 142, 76, 60, 60},
        {"SHIFT", 42, 10, 142, 86, 45},
        {"SPACE", 57, 102, 142, 100, 45}
    };
    config.num_keys = 6;
    for (int i=0; i<6; i++) config.keys[i] = defs[i];

    char actual_path[512] = {0};
    if (path) {
        strncpy(actual_path, path, sizeof(actual_path)-1);
    } else {
        snprintf(actual_path, sizeof(actual_path), "%s", inputvis_config_path());
    }

    if (!actual_path[0]) return;

    FILE *f = fopen(actual_path, "r");
    if (!f) {
        fprintf(stderr, "Config file not found at %s. Using defaults.\n", actual_path);
        return;
    }

    char *line = NULL;
    size_t len = 0;
    bool keys_reset = false;

    while (getline(&line, &len, f) != -1) {
        char *tline = trim_whitespace(line);
        if (tline[0] == '#' || tline[0] == '\0') continue;

        char *eq = strchr(tline, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim_whitespace(tline);
        char *val = trim_whitespace(eq + 1);

        if (strcmp(key, "font") == 0) strncpy(config.font, val, sizeof(config.font)-1);
        else if (strcmp(key, "font_size") == 0) config.font_size = atof(val);
        else if (strcmp(key, "scale") == 0) config.scale = atof(val);
        else if (strcmp(key, "time_threshold") == 0) config.time_threshold = strtoull(val, NULL, 10);
        else if (strcmp(key, "color_active") == 0) parse_hex_color(val, config.color_active);
        else if (strcmp(key, "color_outline") == 0) parse_hex_color(val, config.color_outline);
        else if (strcmp(key, "color_text") == 0) parse_hex_color(val, config.color_text);
        else if (strcmp(key, "color_background") == 0) parse_hex_color(val, config.color_bg);
        else if (strcmp(key, "width") == 0) config.width = atoi(val);
        else if (strcmp(key, "height") == 0) config.height = atoi(val);
        else if (strcmp(key, "margin_top") == 0) config.margin_top = atoi(val);
        else if (strcmp(key, "margin_right") == 0) config.margin_right = atoi(val);
        else if (strcmp(key, "margin_bottom") == 0) config.margin_bottom = atoi(val);
        else if (strcmp(key, "margin_left") == 0) config.margin_left = atoi(val);
        else if (strcmp(key, "mouse_offset_x") == 0) config.mouse_offset_x = atof(val);
        else if (strcmp(key, "mouse_offset_y") == 0) config.mouse_offset_y = atof(val);
        else if (strcmp(key, "mouse_scale") == 0) config.mouse_scale = atof(val);
        else if (strcmp(key, "anchor") == 0) {
            config.anchor = 0;
            if (strstr(val, "bottom")) config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
            if (strstr(val, "top")) config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
            if (strstr(val, "left")) config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
            if (strstr(val, "right")) config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
        }
        else if (strcmp(key, "key") == 0) {
            if (!keys_reset) { config.num_keys = 0; keys_reset = true; }
            if (config.num_keys < MAX_KEYS) {
                struct key_config *kc = &config.keys[config.num_keys];
                char label[32];
                if (sscanf(val, "%31[^,],%u,%lf,%lf,%lf,%lf", 
                    label, &kc->scancode, &kc->x, &kc->y, &kc->w, &kc->h) == 6) {
                    strncpy(kc->label, label, sizeof(kc->label)-1);
                    kc->label[sizeof(kc->label)-1] = '\0';
                    config.num_keys++;
                }
            }
        }
        else if (strcmp(key, "keyboard") == 0) config.keyboard_enabled = (strcmp(val, "on") == 0 || strcmp(val, "true") == 0);
        else if (strcmp(key, "mouse") == 0) config.mouse_enabled = (strcmp(val, "on") == 0 || strcmp(val, "true") == 0);
        else if (strcmp(key, "controller") == 0) config.controller_mode = parse_controller_mode(val);
        else if (strcmp(key, "controller_scale") == 0) config.controller_scale = atof(val);
        else if (strcmp(key, "controller_offset_x") == 0) config.controller_offset_x = atof(val);
        else if (strcmp(key, "controller_offset_y") == 0) config.controller_offset_y = atof(val);
        else if (strcmp(key, "controller_swap_xy") == 0) config.controller_swap_xy = (strcmp(val, "on") == 0 || strcmp(val, "true") == 0);
        else if (strcmp(key, "timer_enabled") == 0) config.timer_enabled = (strcmp(val, "on") == 0 || strcmp(val, "true") == 0);
        else if (strcmp(key, "timer_offset_x") == 0) config.timer_offset_x = atoi(val);
        else if (strcmp(key, "timer_offset_y") == 0) config.timer_offset_y = atoi(val);
        else if (strcmp(key, "timer_scale") == 0) config.timer_scale = atof(val);
        else if (strcmp(key, "timer_font_size") == 0) config.timer_font_size = atof(val);
        else if (strcmp(key, "layout_swap") == 0) config.layout_swap = (strcmp(val, "true") == 0 || strcmp(val, "on") == 0);
        else if (strcmp(key, "layout_mode") == 0) strncpy(config.layout_mode, val, sizeof(config.layout_mode)-1);
        else if (strcmp(key, "keyboard_offset_x") == 0) config.keyboard_offset_x = atof(val);
        else if (strcmp(key, "keyboard_offset_y") == 0) config.keyboard_offset_y = atof(val);
    }

    /* Cache auto-mode layout values so reconfigure_layout doesn't need disk I/O */
    config.auto_anchor = config.anchor;
    config.auto_margin_top = config.margin_top;
    config.auto_margin_right = config.margin_right;
    config.auto_margin_bottom = config.margin_bottom;
    config.auto_margin_left = config.margin_left;
    free(line);
    fclose(f);
}

/* ── Double-buffered frame buffer ──────────────────────────── */
struct frame_buffer {
    struct wl_buffer    *wl_buf;
    void                *data;
    int                  fd;
    cairo_surface_t     *cairo_surface;
    cairo_t             *cr;
    bool                 busy;
    size_t               size;
};

/* ── Application state ─────────────────────────────────────── */
static struct {
    /* wayland globals */
    struct wl_display       *display;
    struct wl_registry      *registry;
    struct wl_compositor    *compositor;
    struct wl_shm           *shm;
    struct zwlr_layer_shell_v1 *layer_shell;

    /* surface */
    struct wl_surface       *surface;
    struct zwlr_layer_surface_v1 *layer_surface;

    /* double-buffered rendering */
    struct frame_buffer      bufs[2];

    /* input */
    struct udev             *udev;
    struct libinput         *li;

    /* ipc */
    int                      sock_fd;

    /* state */
    struct key_state         keys[MAX_KEYS];
    int                      width;
    int                      height;
    bool                     configured;
    volatile sig_atomic_t    should_close;
} app;

/* ── Forward declarations ──────────────────────────────────── */
static void render_frame(void);
static bool force_render = false;  /* bypass skip-no-change on config/layout changes */

/* ── Signal handler ────────────────────────────────────────── */
static void sig_handler(int sig) {
    (void)sig;
    app.should_close = 1;
}

/* ── Helpers ───────────────────────────────────────────────── */
static uint64_t now_usec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
}

static bool is_active(int code, uint64_t now) {
    if (code < 0 || code >= MAX_KEYS) return false;
    struct key_state *k = &app.keys[code];
    /* currently held */
    if (k->last_press_usec > k->last_release_usec) return true;
    /* released within threshold */
    if (k->last_release_usec > 0 &&
        (now - k->last_release_usec) < config.time_threshold)
        return true;
    return false;
}

/* ── SHM buffer creation ──────────────────────────────────── */
static int create_shm_file(size_t size) {
    int fd = memfd_create("inputvis-shm", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)size) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool init_frame_buffer(struct frame_buffer *fb, int w, int h, int stride) {
    fb->size = (size_t)stride * (size_t)h;
    fb->fd = create_shm_file(fb->size);
    if (fb->fd < 0) return false;

    fb->data = mmap(NULL, fb->size, PROT_READ | PROT_WRITE,
                    MAP_SHARED, fb->fd, 0);
    if (fb->data == MAP_FAILED) {
        close(fb->fd);
        fb->fd = -1;
        return false;
    }

    struct wl_shm_pool *pool = wl_shm_create_pool(app.shm, fb->fd, (int32_t)fb->size);
    fb->wl_buf = wl_shm_pool_create_buffer(pool, 0, w, h, stride,
                                            WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);

    fb->cairo_surface = cairo_image_surface_create_for_data(
        fb->data, CAIRO_FORMAT_ARGB32, w, h, stride);
    fb->cr = cairo_create(fb->cairo_surface);
    fb->busy = false;

    return true;
}

static void destroy_frame_buffer(struct frame_buffer *fb) {
    if (fb->cr) { cairo_destroy(fb->cr); fb->cr = NULL; }
    if (fb->cairo_surface) { cairo_surface_destroy(fb->cairo_surface); fb->cairo_surface = NULL; }
    if (fb->wl_buf) { wl_buffer_destroy(fb->wl_buf); fb->wl_buf = NULL; }
    if (fb->data && fb->data != MAP_FAILED) { munmap(fb->data, fb->size); fb->data = NULL; }
    if (fb->fd >= 0) { close(fb->fd); fb->fd = -1; }
    fb->busy = false;
}

static bool create_buffers_for(struct frame_buffer bufs[2], int w, int h) {
    for (int i = 0; i < 2; i++) {
        if (!init_frame_buffer(&bufs[i], w, h, w * 4)) {
            fprintf(stderr, "Failed to create shm buffer %d\n", i);
            /* Clean up any already-created buffer */
            if (i > 0) destroy_frame_buffer(&bufs[0]);
            return false;
        }
    }
    return true;
}

static bool create_buffers(int w, int h) { return create_buffers_for(app.bufs, w, h); }

/* ── Buffer release listener ──────────────────────────────── */
static void buffer_release(void *data, struct wl_buffer *buf) {
    (void)buf;
    struct frame_buffer *fb = data;
    fb->busy = false;
}

static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
};

/* ── Layer surface listener ───────────────────────────────── */
static void layer_surface_configure(void *data,
        struct zwlr_layer_surface_v1 *lsurf,
        uint32_t serial, uint32_t w, uint32_t h) {
    (void)data;
    zwlr_layer_surface_v1_ack_configure(lsurf, serial);

    if (!app.configured) {
        app.width = (int)w ? (int)w : config.width;
        app.height = (int)h ? (int)h : config.height;

        if (!create_buffers(app.width, app.height)) {
            fprintf(stderr, "Failed to create buffers\n");
            app.should_close = 1;
            return;
        }
        for (int i = 0; i < 2; i++)
            wl_buffer_add_listener(app.bufs[i].wl_buf, &buffer_listener, &app.bufs[i]);
        app.configured = true;
        force_render = true;
        reconfigure_layout();
    }
    
    /* Wayland protocol requires a surface commit to apply the configure event.
       If we don't render and commit here, the compositor state desyncs and the 
       layer can bounce or glitch when other windows open. */
    if (app.configured) {
        force_render = true;
        render_frame();
    }
}

static void layer_surface_closed(void *data,
        struct zwlr_layer_surface_v1 *lsurf) {
    (void)data; (void)lsurf;
    app.should_close = 1;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
    .configure = layer_surface_configure,
    .closed    = layer_surface_closed,
};

/* ── Registry listener ────────────────────────────────────── */
static void registry_global(void *data, struct wl_registry *reg,
        uint32_t name, const char *iface, uint32_t ver) {
    (void)data; (void)ver;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        app.compositor = wl_registry_bind(reg, name,
            &wl_compositor_interface, 4);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        app.shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
        app.layer_shell = wl_registry_bind(reg, name,
            &zwlr_layer_shell_v1_interface, 1);
    }
}

static void registry_global_remove(void *data, struct wl_registry *reg,
        uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global        = registry_global,
    .global_remove = registry_global_remove,
};

/* ── Match timer (two-player stopwatch on its own layer surface) ── */
static struct {
    struct match_timer players[2];
    int active;            /* 0 or 1 */
    int winner;            /* 0 = none, else player number */
} match;

static struct {
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer;
    struct frame_buffer bufs[2];
    int w, h;              /* size of the current buffers */
    bool dirty;            /* redraw even if the text did not change */
    char shown[2][16];     /* last drawn times: skip identical frames */
    uint64_t last_render_usec;
} tmr;

static bool match_running(void) {
    return match.players[0].running || match.players[1].running;
}

/* "<verb> [1|2]"; with no player number the verb applies to the active player. */
static bool match_command(const char *cmd, uint64_t now_ms) {
    char verb[16];
    int p = 0;
    if (sscanf(cmd, "%15s %d", verb, &p) < 1 || p < 0 || p > 2) return false;
    int i = p ? p - 1 : match.active;
    struct match_timer *t = &match.players[i];

    if (strcmp(verb, "toggle") == 0) {
        if (t->running) match_timer_pause(t, now_ms);
        else match_timer_start(t, now_ms);
        match.active = i;
    } else if (strcmp(verb, "start") == 0) {
        match_timer_start(t, now_ms);
        match.active = i;
    } else if (strcmp(verb, "pause") == 0) {
        match_timer_pause(t, now_ms);
    } else if (strcmp(verb, "switch") == 0 || strcmp(verb, "select") == 0) {
        match.active = p ? i : 1 - match.active;
    } else if (strcmp(verb, "reset") == 0) {
        if (!p) { memset(&match, 0, sizeof(match)); }
        else {
            match_timer_init(t);
            match.active = i;
            if (match.winner == p) match.winner = 0;
        }
    } else if (strcmp(verb, "winner") == 0 && p) {
        match_timer_finish(t, now_ms);
        match.winner = p;
        match.active = 1 - i;  /* next toggle goes to the other player */
    } else {
        return false;
    }
    tmr.dirty = true;
    return true;
}

static void format_match_time(uint64_t ms, char out[16]) {
    snprintf(out, 16, "%02llu:%02llu.%03llu",
             (unsigned long long)(ms / 60000) % 100,
             (unsigned long long)(ms / 1000) % 60,
             (unsigned long long)ms % 1000);
}

static const char *match_player_state(int i) {
    const struct match_timer *t = &match.players[i];
    return t->running ? "running" : t->finished ? "finished" : t->elapsed_ms ? "paused" : "stopped";
}

static double timer_font_px(void) {
    double fs = config.timer_font_size > 4.0 ? config.timer_font_size : config.font_size;
    return fs * (config.timer_scale > 0.05 ? config.timer_scale : 1.0);
}

/* Layout is proportional to the font: label column, time column, two rows. */
static void timer_content_size(int *w, int *h) {
    double fs = timer_font_px();
    *w = (int)ceil(fs * 15.0);
    *h = (int)ceil(fs * 3.6);
}

static void timer_surface_destroy(void);

static void timer_layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                                  uint32_t serial, uint32_t w, uint32_t h) {
    (void)data;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    if (!w || !h) return;
    if ((int)w != tmr.w || (int)h != tmr.h || !tmr.bufs[0].wl_buf) {
        for (int i = 0; i < 2; i++) destroy_frame_buffer(&tmr.bufs[i]);
        if (!create_buffers_for(tmr.bufs, (int)w, (int)h)) { app.should_close = 1; return; }
        for (int i = 0; i < 2; i++)
            wl_buffer_add_listener(tmr.bufs[i].wl_buf, &buffer_listener, &tmr.bufs[i]);
        tmr.w = (int)w;
        tmr.h = (int)h;
    }
    tmr.dirty = true;
}

static void timer_layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
    (void)data; (void)ls;
    timer_surface_destroy();  /* compositor dropped it; recreated on next reload/set */
}

static const struct zwlr_layer_surface_v1_listener timer_layer_listener = {
    .configure = timer_layer_configure,
    .closed    = timer_layer_closed,
};

static void timer_surface_destroy(void) {
    for (int i = 0; i < 2; i++) destroy_frame_buffer(&tmr.bufs[i]);
    if (tmr.layer) zwlr_layer_surface_v1_destroy(tmr.layer);
    if (tmr.surface) wl_surface_destroy(tmr.surface);
    tmr.layer = NULL;
    tmr.surface = NULL;
    tmr.w = tmr.h = 0;
}

/* Create/destroy/reposition the timer surface to match config. */
static void timer_surface_update(void) {
    if (!config.timer_enabled) { timer_surface_destroy(); return; }
    int cw, ch;
    timer_content_size(&cw, &ch);
    /* Anchored top-only, the surface is centered; widen it to shift by offset_x. */
    int w = cw + 2 * abs(config.timer_offset_x);
    if (!tmr.surface) {
        tmr.surface = wl_compositor_create_surface(app.compositor);
        struct wl_region *empty = wl_compositor_create_region(app.compositor);
        wl_surface_set_input_region(tmr.surface, empty);  /* click-through */
        wl_region_destroy(empty);
        tmr.layer = zwlr_layer_shell_v1_get_layer_surface(app.layer_shell, tmr.surface, NULL,
            ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "inputvis-timer");
        zwlr_layer_surface_v1_set_anchor(tmr.layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP);
        zwlr_layer_surface_v1_set_exclusive_zone(tmr.layer, -1);
        zwlr_layer_surface_v1_set_keyboard_interactivity(tmr.layer,
            ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        zwlr_layer_surface_v1_add_listener(tmr.layer, &timer_layer_listener, NULL);
    }
    zwlr_layer_surface_v1_set_size(tmr.layer, w, ch);
    zwlr_layer_surface_v1_set_margin(tmr.layer, config.timer_offset_y > 0 ? config.timer_offset_y : 0, 0, 0, 0);
    wl_surface_commit(tmr.surface);  /* configure arrives with the new size */
    tmr.dirty = true;
}

static void render_timer(uint64_t now_usec_val) {
    if (!tmr.surface || !tmr.w) return;
    uint64_t now_ms = now_usec_val / 1000;
    char text[2][16];
    for (int i = 0; i < 2; i++)
        format_match_time(match_timer_elapsed_ms(&match.players[i], now_ms), text[i]);
    if (!tmr.dirty && memcmp(text, tmr.shown, sizeof(text)) == 0) return;

    struct frame_buffer *fb = !tmr.bufs[0].busy ? &tmr.bufs[0] : !tmr.bufs[1].busy ? &tmr.bufs[1] : NULL;
    if (!fb) { tmr.dirty = true; return; }  /* retried after a buffer release */

    cairo_t *cr = fb->cr;
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, config.color_bg[0], config.color_bg[1], config.color_bg[2], config.color_bg[3]);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    double fs = timer_font_px();
    int cw, ch;
    timer_content_size(&cw, &ch);
    cairo_translate(cr, (tmr.w - cw) / 2 + config.timer_offset_x, 0);
    cairo_select_font_face(cr, config.font, CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, fs);
    for (int i = 0; i < 2; i++) {
        const double *c = (match.winner == i + 1 || match.players[i].running) ? config.color_active
                        : match.active == i ? config.color_text : config.color_outline;
        cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3]);
        double y = fs * (1.4 + 1.5 * i);
        cairo_move_to(cr, fs * 0.6, y);
        cairo_show_text(cr, i ? "PLAYER 2" : "PLAYER 1");
        cairo_move_to(cr, fs * 7.4, y);
        cairo_show_text(cr, text[i]);
    }
    cairo_identity_matrix(cr);
    cairo_surface_flush(fb->cairo_surface);

    wl_surface_attach(tmr.surface, fb->wl_buf, 0, 0);
    wl_surface_damage_buffer(tmr.surface, 0, 0, tmr.w, tmr.h);
    wl_surface_commit(tmr.surface);
    fb->busy = true;
    memcpy(tmr.shown, text, sizeof(text));
    tmr.dirty = false;
    tmr.last_render_usec = now_usec_val;
}

/* ── Frontend Rendering Functions ─────────────────────────── */

static void render_key(cairo_t *cr, struct key_config *key, bool active) {
    double radius = 6.0;
    double x = key->x, y = key->y, w = key->w, h = key->h;

    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - radius, y + radius, radius, -M_PI/2, 0);
    cairo_arc(cr, x + w - radius, y + h - radius, radius, 0, M_PI/2);
    cairo_arc(cr, x + radius, y + h - radius, radius, M_PI/2, M_PI);
    cairo_arc(cr, x + radius, y + radius, radius, M_PI, 3*M_PI/2);
    cairo_close_path(cr);

    if (active) {
        cairo_set_source_rgba(cr, config.color_active[0], config.color_active[1], config.color_active[2], config.color_active[3]);
        cairo_fill_preserve(cr);
    }

    cairo_set_source_rgba(cr, config.color_outline[0], config.color_outline[1], config.color_outline[2], config.color_outline[3]);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    cairo_set_source_rgba(cr, config.color_text[0], config.color_text[1], config.color_text[2], config.color_text[3]);

    cairo_text_extents_t extents;
    cairo_text_extents(cr, key->label, &extents);

    cairo_move_to(cr, x + w/2 - extents.width/2 - extents.x_bearing,
                      y + h/2 - extents.height/2 - extents.y_bearing);
    cairo_show_text(cr, key->label);
}

static void render_all_keys(cairo_t *cr, uint64_t now) {
    /* Set font once per frame, not per key */
    cairo_select_font_face(cr, config.font, CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, config.font_size);
    for (int i = 0; i < config.num_keys; i++) {
        bool active = is_active(config.keys[i].scancode, now);
        render_key(cr, &config.keys[i], active);
    }
}

static void _draw_rounded_poly(cairo_t *cr, double points[][2], double radii[], int n) {
    if (n < 3) return;

    for (int i = 0; i < n; i++) {
        int prev = (i - 1 + n) % n;
        int next = (i + 1) % n;

        double x0 = points[prev][0], y0 = points[prev][1];
        double x1 = points[i][0],    y1 = points[i][1];
        double x2 = points[next][0], y2 = points[next][1];

        double dx0 = x0 - x1, dy0 = y0 - y1;
        double len0 = sqrt(dx0*dx0 + dy0*dy0);
        double ux0 = len0 > 0 ? dx0 / len0 : 0;
        double uy0 = len0 > 0 ? dy0 / len0 : 0;

        double dx2 = x2 - x1, dy2 = y2 - y1;
        double len2 = sqrt(dx2*dx2 + dy2*dy2);
        double ux2 = len2 > 0 ? dx2 / len2 : 0;
        double uy2 = len2 > 0 ? dy2 / len2 : 0;

        double r = radii[i];
        if (r > len0 / 2.0) r = len0 / 2.0;
        if (r > len2 / 2.0) r = len2 / 2.0;

        double tx0 = x1 + ux0 * r;
        double ty0 = y1 + uy0 * r;

        double tx2 = x1 + ux2 * r;
        double ty2 = y1 + uy2 * r;

        if (i == 0) {
            cairo_move_to(cr, tx0, ty0);
        } else {
            cairo_line_to(cr, tx0, ty0);
        }

        cairo_curve_to(cr, x1, y1, x1, y1, tx2, ty2);
    }
    cairo_close_path(cr);
}

static void draw_mouse_lmb(cairo_t *cr) {
    double pts[][2] = {{25,10}, {47,6}, {47,19}, {41,19}, {41,43}, {12,43}};
    double rads[] = {8, 8, 3, 3, 4, 4};
    _draw_rounded_poly(cr, pts, rads, 6);
}

static void draw_mouse_rmb(cairo_t *cr) {
    double pts[][2] = {{51,6}, {73,10}, {86,43}, {57,43}, {57,19}, {51,19}};
    double rads[] = {8, 8, 4, 4, 3, 3};
    _draw_rounded_poly(cr, pts, rads, 6);
}

static void draw_mouse_palm(cairo_t *cr) {
    cairo_move_to(cr, 10, 47);
    cairo_line_to(cr, 88, 47);
    cairo_line_to(cr, 76, 107);
    cairo_line_to(cr, 22, 107);
    cairo_close_path(cr);
}

static void draw_mouse_wheel(cairo_t *cr) {
    double x = 45, y = 22, w = 8, h = 18, radius = 4;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - radius, y + radius, radius, -M_PI/2, 0);
    cairo_arc(cr, x + w - radius, y + h - radius, radius, 0, M_PI/2);
    cairo_arc(cr, x + radius, y + h - radius, radius, M_PI/2, M_PI);
    cairo_arc(cr, x + radius, y + radius, radius, M_PI, 3*M_PI/2);
    cairo_close_path(cr);
}

static void draw_side_btn1(cairo_t *cr) {
    cairo_move_to(cr, 6, 52);
    cairo_line_to(cr, 11, 52);
    cairo_line_to(cr, 14, 67);
    cairo_line_to(cr, 9, 67);
    cairo_close_path(cr);
}

static void draw_side_btn2(cairo_t *cr) {
    cairo_move_to(cr, 10, 72);
    cairo_line_to(cr, 15, 72);
    cairo_line_to(cr, 18, 87);
    cairo_line_to(cr, 13, 87);
    cairo_close_path(cr);
}

static void fill_and_stroke_active(cairo_t *cr, bool active) {
    if (active) {
        cairo_set_source_rgba(cr, config.color_active[0], config.color_active[1], config.color_active[2], config.color_active[3]);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 4.0);
        cairo_stroke(cr);
    } else {
        cairo_new_path(cr); /* clear path if not active */
    }
}

static bool last_active_state[MAX_KEYS];
static bool prev_active_state[MAX_KEYS];  /* for skip-no-change detection */

static int tracked_codes[MAX_KEYS + 32];
static int num_tracked = 0;
static bool render_dirty = false;
static uint64_t last_render_usec = 0;
#define RENDER_INTERVAL_USEC 16000  /* ~60fps cap */

static void build_tracked_keys(void) {
    num_tracked = 0;
    for (int i = 0; i < config.num_keys; i++) {
        if (config.keys[i].scancode < MAX_KEYS)
            tracked_codes[num_tracked++] = config.keys[i].scancode;
    }
    int mouse_btns[] = {272, 273, 274, 275, 276};
    for (int i = 0; i < 5; i++) {
        if (mouse_btns[i] < MAX_KEYS)
            tracked_codes[num_tracked++] = mouse_btns[i];
    }
    if (config.controller_mode != CTRL_OFF) {
        for (int c = BTN_SOUTH; c <= BTN_THUMBR; c++) tracked_codes[num_tracked++] = c;
        for (int c = BTN_DPAD_UP; c <= BTN_DPAD_RIGHT; c++) tracked_codes[num_tracked++] = c;
    }
}

/* ── Layer surface re-apply (for live position/margin changes) ── */
static void reapply_layer_surface(void) {
    if (!app.layer_surface) return;
    
    uint32_t anchor = config.anchor;
    int mt = config.margin_top, mr = config.margin_right;
    int mb = config.margin_bottom, ml = config.margin_left;
    
    if (strcmp(config.layout_mode, "manual") == 0) {
        anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
        // margins will be calculated and set before calling reapply_layer_surface in manual mode,
        // but we store them in config.margin_top and config.margin_left for now
    }
    
    zwlr_layer_surface_v1_set_anchor(app.layer_surface, anchor);
    zwlr_layer_surface_v1_set_margin(app.layer_surface, mt, mr, mb, ml);
    zwlr_layer_surface_v1_set_size(app.layer_surface, config.width, config.height);
}

/* ── Dynamic surface resize ───────────────────────────────── */
static bool resize_surface(int new_w, int new_h) {
    if (new_w == app.width && new_h == app.height) return true;
    /* tear down both buffers */
    for (int i = 0; i < 2; i++)
        destroy_frame_buffer(&app.bufs[i]);
    /* create new */
    app.width = new_w;
    app.height = new_h;
    if (!create_buffers(new_w, new_h)) {
        fprintf(stderr, "Failed to resize buffers to %dx%d\n", new_w, new_h);
        app.should_close = 1;
        return false;
    }
    for (int i = 0; i < 2; i++)
        wl_buffer_add_listener(app.bufs[i].wl_buf, &buffer_listener, &app.bufs[i]);
    zwlr_layer_surface_v1_set_size(app.layer_surface, new_w, new_h);
    force_render = true;
    return true;
}

/* ── Gamepads (read from evdev directly: libinput ignores joysticks) ── */
#define MAX_PADS 4
#define CTRL_W 244.0   /* authored size of the controller drawing */
#define CTRL_H 160.0
enum { PV_LX, PV_LY, PV_RX, PV_RY, PV_LT, PV_RT, PV_COUNT };

struct pad_dev {
    int fd;
    char node[64];
    struct pad_axes ax;
    struct input_absinfo info[PAD_ABS_COUNT];
};
static struct pad_dev pads[MAX_PADS];
static int num_pads;
static struct udev_monitor *pad_mon;
static double pad_val[PV_COUNT];   /* sticks -1..1, triggers 0..1 */
static int pad_drawn_q[PV_COUNT];  /* quantized values on screen: skip sub-pixel jitter */
static bool pad_analog_triggers;   /* any pad has analog triggers (else use BTN_TL2/TR2) */

static bool controller_visible(void) {
    return config.controller_mode == CTRL_ON ||
           (config.controller_mode == CTRL_AUTO && num_pads > 0);
}

static void pad_set_key(int code, bool pressed, uint64_t t) {
    struct key_state *k = &app.keys[code];
    bool held = k->last_press_usec > k->last_release_usec;
    if (pressed && !held) k->last_press_usec = t;
    else if (!pressed && held) k->last_release_usec = t;
    else return;
    render_dirty = true;
}

static void pad_set_val(int which, double v) {
    pad_val[which] = v;
    if ((int)lround(v * 32) != pad_drawn_q[which]) { force_render = true; render_dirty = true; }
}

static void pad_refresh_flags(void) {
    pad_analog_triggers = false;
    for (int i = 0; i < num_pads; i++)
        if (pads[i].ax.lt >= 0 || pads[i].ax.rt >= 0) pad_analog_triggers = true;
}

static void pad_open(const char *node) {
    if (num_pads >= MAX_PADS || strncmp(node, "/dev/input/event", 16) != 0) return;
    for (int i = 0; i < num_pads; i++)
        if (strcmp(pads[i].node, node) == 0) return;
    int fd = open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "gamepad %s: %s\n", node, strerror(errno)); return; }
    int clk = CLOCK_MONOTONIC;  /* event times must match now_usec() */
    ioctl(fd, EVIOCSCLOCKID, &clk);

    struct pad_dev *p = &pads[num_pads];
    memset(p, 0, sizeof(*p));
    p->fd = fd;
    snprintf(p->node, sizeof(p->node), "%s", node);
    unsigned long bits[PAD_ABS_COUNT / (8 * sizeof(long))] = {0};
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(bits)), bits);
    bool has[PAD_ABS_COUNT] = {0};
    for (int c = 0; c < PAD_ABS_COUNT; c++) {
        has[c] = (bits[c / (8 * sizeof(long))] >> (c % (8 * sizeof(long)))) & 1;
        if (has[c]) ioctl(fd, EVIOCGABS(c), &p->info[c]);
    }
    pad_pick_axes(has, &p->ax);
    num_pads++;
    pad_refresh_flags();
}

static void pad_close(int i) {
    close(pads[i].fd);
    pads[i] = pads[--num_pads];
    pad_refresh_flags();
    if (num_pads == 0) {
        /* unplugged mid-press: release everything so nothing stays lit */
        uint64_t now = now_usec();
        for (int c = BTN_SOUTH; c <= BTN_THUMBR; c++) pad_set_key(c, false, now);
        for (int c = BTN_DPAD_UP; c <= BTN_DPAD_RIGHT; c++) pad_set_key(c, false, now);
        for (int v = 0; v < PV_COUNT; v++) pad_set_val(v, 0);
    }
}

static void pad_axis(struct pad_dev *p, int code, int value, uint64_t t) {
    if (code == ABS_HAT0X) {
        pad_set_key(BTN_DPAD_LEFT, value < 0, t);
        pad_set_key(BTN_DPAD_RIGHT, value > 0, t);
        return;
    }
    if (code == ABS_HAT0Y) {
        pad_set_key(BTN_DPAD_UP, value < 0, t);
        pad_set_key(BTN_DPAD_DOWN, value > 0, t);
        return;
    }
    if (code >= PAD_ABS_COUNT) return;
    const struct input_absinfo *ai = &p->info[code];
    int map[PV_COUNT] = { p->ax.lx, p->ax.ly, p->ax.rx, p->ax.ry, p->ax.lt, p->ax.rt };
    for (int v = 0; v < PV_COUNT; v++) {
        if (map[v] != code) continue;
        pad_set_val(v, v >= PV_LT ? pad_norm_trigger(value, ai->minimum, ai->maximum, ai->flat)
                                  : pad_norm_stick(value, ai->minimum, ai->maximum, ai->flat));
    }
}

/* Returns false if the device went away and was closed. */
static bool pad_read(int i) {
    struct pad_dev *p = &pads[i];
    struct input_event ev[64];
    for (;;) {
        ssize_t n = read(p->fd, ev, sizeof(ev));
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return true;
        if (n <= 0) { pad_close(i); return false; }  /* ENODEV: unplugged */
        for (size_t k = 0; k < (size_t)n / sizeof(ev[0]); k++) {
            uint64_t t = (uint64_t)ev[k].input_event_sec * 1000000 + ev[k].input_event_usec;
            if (ev[k].type == EV_KEY && ev[k].value != 2 && ev[k].code < MAX_KEYS)
                pad_set_key(ev[k].code, ev[k].value != 0, t);
            else if (ev[k].type == EV_ABS)
                pad_axis(p, ev[k].code, ev[k].value, t);
        }
    }
}

static void pad_scan(void) {
    struct udev_enumerate *en = udev_enumerate_new(app.udev);
    udev_enumerate_add_match_subsystem(en, "input");
    udev_enumerate_add_match_property(en, "ID_INPUT_JOYSTICK", "1");
    udev_enumerate_scan_devices(en);
    struct udev_list_entry *e;
    udev_list_entry_foreach(e, udev_enumerate_get_list_entry(en)) {
        struct udev_device *d = udev_device_new_from_syspath(app.udev, udev_list_entry_get_name(e));
        const char *node = d ? udev_device_get_devnode(d) : NULL;
        if (node) pad_open(node);
        if (d) udev_device_unref(d);
    }
    udev_enumerate_unref(en);
}

/* Open/close devices and the hotplug monitor to match config.controller_mode. */
static void pad_sync(void) {
    if (!app.udev) return;
    if (config.controller_mode == CTRL_OFF) {
        while (num_pads) pad_close(num_pads - 1);
        if (pad_mon) { udev_monitor_unref(pad_mon); pad_mon = NULL; }
    } else {
        if (!pad_mon) {
            pad_mon = udev_monitor_new_from_netlink(app.udev, "udev");
            if (pad_mon) {
                udev_monitor_filter_add_match_subsystem_devtype(pad_mon, "input", NULL);
                udev_monitor_enable_receiving(pad_mon);
            }
        }
        pad_scan();
    }
    build_tracked_keys();
    reconfigure_layout();
    force_render = true;
    render_dirty = true;
}

static void pad_hotplug(void) {
    struct udev_device *d = udev_monitor_receive_device(pad_mon);
    if (!d) return;
    const char *action = udev_device_get_action(d);
    const char *node = udev_device_get_devnode(d);
    const char *joy = udev_device_get_property_value(d, "ID_INPUT_JOYSTICK");
    bool before = controller_visible();
    if (node && action && strcmp(action, "add") == 0 && joy && strcmp(joy, "1") == 0) {
        pad_open(node);
    } else if (node && action && strcmp(action, "remove") == 0) {
        for (int i = 0; i < num_pads; i++)
            if (strcmp(pads[i].node, node) == 0) { pad_close(i); break; }
    }
    udev_device_unref(d);
    if (controller_visible() != before) { reconfigure_layout(); force_render = true; render_dirty = true; }
}

/* ── Controller drawing (authored in CTRL_W x CTRL_H units) ── */
/* ── Controller drawing (authored in CTRL_W x CTRL_H units) ── */
static void pad_rrect(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI/2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI/2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI/2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3*M_PI/2);
    cairo_close_path(cr);
}

static void pad_paint(cairo_t *cr, bool active) {
    if (active) {
        cairo_set_source_rgba(cr, config.color_active[0], config.color_active[1], config.color_active[2], config.color_active[3]);
        cairo_fill_preserve(cr);
    }
    cairo_set_source_rgba(cr, config.color_outline[0], config.color_outline[1], config.color_outline[2], config.color_outline[3]);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);
}

static void pad_label(cairo_t *cr, double cx, double cy, const char *s, const double c[4]) {
    cairo_text_extents_t e;
    cairo_text_extents(cr, s, &e);
    cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3]);
    cairo_move_to(cr, cx - e.width / 2 - e.x_bearing, cy - e.height / 2 - e.y_bearing);
    cairo_show_text(cr, s);
}

/* Trigger: outline + fill rising from the bottom with the analog value. */
static void pad_trigger(cairo_t *cr, double x, double y, double w, double h, double v, const char *lbl) {
    if (v > 0) {
        cairo_save(cr);
        pad_rrect(cr, x, y, w, h, 4);
        cairo_clip(cr);
        cairo_rectangle(cr, x, y + h * (1 - v), w, h * v);
        cairo_set_source_rgba(cr, config.color_active[0], config.color_active[1], config.color_active[2], config.color_active[3]);
        cairo_fill(cr);
        cairo_restore(cr);
    }
    pad_rrect(cr, x, y, w, h, 4);
    pad_paint(cr, false);
    pad_label(cr, x + w / 2, y + h / 2, lbl, config.color_text);
}

static void pad_stick(cairo_t *cr, double cx, double cy, double ring, double knob,
                      double vx, double vy, bool clicked) {
    cairo_arc(cr, cx, cy, ring, 0, 2 * M_PI);
    pad_paint(cr, false);
    double travel = ring - knob;
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx + vx * travel, cy + vy * travel, knob, 0, 2 * M_PI);
    pad_paint(cr, clicked);
}

static void render_controller(cairo_t *cr, uint64_t now) {
    bool lt_d = is_active(BTN_TL2, now), rt_d = is_active(BTN_TR2, now);
    double lt = pad_analog_triggers ? pad_val[PV_LT] : lt_d;
    double rt = pad_analog_triggers ? pad_val[PV_RT] : rt_d;

    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_select_font_face(cr, config.font, CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9);

    /* body */
    cairo_move_to(cr, 62, 30);
    cairo_line_to(cr, 182, 30);
    cairo_curve_to(cr, 217, 30, 234, 60, 238, 100);
    cairo_curve_to(cr, 242, 140, 227, 158, 207, 155);
    cairo_curve_to(cr, 192, 152, 182, 135, 172, 120);
    cairo_line_to(cr, 72, 120);
    cairo_curve_to(cr, 62, 135, 52, 152, 37, 155);
    cairo_curve_to(cr, 17, 158, 2, 140, 6, 100);
    cairo_curve_to(cr, 10, 60, 27, 30, 62, 30);
    cairo_close_path(cr);
    pad_paint(cr, false);

    /* stacked onto the body: bumpers rest on its top edge (y=30), triggers on the bumpers */
    pad_trigger(cr, 36, 6, 44, 14, lt, "LT");
    pad_trigger(cr, 164, 6, 44, 14, rt, "RT");
    pad_rrect(cr, 30, 20, 56, 10, 4);  pad_paint(cr, is_active(BTN_TL, now));
    pad_rrect(cr, 158, 20, 56, 10, 4); pad_paint(cr, is_active(BTN_TR, now));

    pad_stick(cr, 64, 68, 18, 10, pad_val[PV_LX], pad_val[PV_LY], is_active(BTN_THUMBL, now));
    pad_stick(cr, 152, 98, 16, 9, pad_val[PV_RX], pad_val[PV_RY], is_active(BTN_THUMBR, now));

    /* d-pad arms around (94,98) */
    cairo_rectangle(cr, 88, 79, 12, 13);  pad_paint(cr, is_active(BTN_DPAD_UP, now));
    cairo_rectangle(cr, 88, 104, 12, 13); pad_paint(cr, is_active(BTN_DPAD_DOWN, now));
    cairo_rectangle(cr, 75, 92, 13, 12);  pad_paint(cr, is_active(BTN_DPAD_LEFT, now));
    cairo_rectangle(cr, 100, 92, 13, 12); pad_paint(cr, is_active(BTN_DPAD_RIGHT, now));

    pad_rrect(cr, 104, 57, 14, 8, 4); pad_paint(cr, is_active(BTN_SELECT, now));
    pad_rrect(cr, 126, 57, 14, 8, 4); pad_paint(cr, is_active(BTN_START, now));
    cairo_new_sub_path(cr);
    cairo_arc(cr, 122, 80, 6, 0, 2 * M_PI); pad_paint(cr, is_active(BTN_MODE, now));

    /* face buttons: most pads (xpad, generic HID) send BTN_X=307 for X and BTN_Y=308 for Y,
     * despite the spec naming 307 "north"; controller_swap_xy flips it for spec-following pads.
     * Dark cap with a colored glyph, filled with its own color when pressed. */
    int code_x = config.controller_swap_xy ? BTN_Y : BTN_X;
    int code_y = config.controller_swap_xy ? BTN_X : BTN_Y;
    static const double cap[4] = {0.094, 0.094, 0.11, 0.91};
    static const double glyph_on[4] = {0.094, 0.094, 0.11, 1};
    const struct { int code; double x, y; const char *lbl; double c[4]; } face[] = {
        { code_y,   182, 49, "Y", {0.96, 0.78, 0.20, 1} },
        { BTN_B,    199, 66, "B", {0.91, 0.27, 0.29, 1} },
        { BTN_A,    182, 83, "A", {0.44, 0.76, 0.30, 1} },
        { code_x,   165, 66, "X", {0.25, 0.56, 0.88, 1} },
    };
    cairo_set_font_size(cr, 10);
    for (int i = 0; i < 4; i++) {
        bool on = is_active(face[i].code, now);
        const double *fill = on ? face[i].c : cap;
        const double *ring = on ? face[i].c : config.color_outline;
        cairo_new_sub_path(cr);
        cairo_arc(cr, face[i].x, face[i].y, 9, 0, 2 * M_PI);
        cairo_set_source_rgba(cr, fill[0], fill[1], fill[2], fill[3]);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, ring[0], ring[1], ring[2], ring[3]);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);
        pad_label(cr, face[i].x, face[i].y, face[i].lbl, on ? glyph_on : face[i].c);
    }

    for (int v = 0; v < PV_COUNT; v++) pad_drawn_q[v] = (int)lround(pad_val[v] * 32);
}

/* ── Manual mode: compute bounds and auto-resize surface ─── */
static void reconfigure_layout(void) {
    if (!app.configured) return;
    target_kb_ox = 0;
    target_kb_oy = 0;
    target_m_ox = 0;
    target_m_oy = 0;
    target_c_ox = 0;
    target_c_oy = 0;

    bool ctl = controller_visible();
    double cw = CTRL_W * config.controller_scale;
    double ch = CTRL_H * config.controller_scale;
    double kb_w = 204.0 * config.scale;
    double kb_h = 189.0 * config.scale;
    double mw = 90.0 * config.mouse_scale;
    double mh = 110.0 * config.mouse_scale;

    if (strcmp(config.layout_mode, "manual") != 0) {
        /* auto mode: restore cached anchor/margins (no disk I/O) */
        config.anchor = config.auto_anchor;
        config.margin_top = config.auto_margin_top;
        config.margin_right = config.auto_margin_right;
        config.margin_bottom = config.auto_margin_bottom;
        config.margin_left = config.auto_margin_left;
        reapply_layer_surface();
        
        /* Compute auto offsets */
        target_m_oy = fmax(0, kb_h - mh);
        target_kb_oy = fmax(0, mh - kb_h);
        
        if (config.keyboard_enabled && config.mouse_enabled) {
            if (config.layout_swap) {
                target_m_ox = 0.0;
                target_kb_ox = mw + 10.0;
            } else {
                target_kb_ox = 0.0;
                target_m_ox = kb_w + 10.0;
            }
        } else if (!config.keyboard_enabled && config.mouse_enabled) {
            target_m_ox = 4.0;
            target_m_oy = 4.0;
            target_kb_oy = 0;
        }

        /* controller goes right of the others, all bottom-aligned */
        if (ctl) {
            double right = 0, bottom = 0;
            if (config.keyboard_enabled) { right = fmax(right, target_kb_ox + kb_w); bottom = fmax(bottom, target_kb_oy + kb_h); }
            if (config.mouse_enabled) { right = fmax(right, target_m_ox + mw); bottom = fmax(bottom, target_m_oy + mh); }
            target_c_ox = right > 0 ? right + 10.0 : 0;
            if (ch > bottom) {
                target_kb_oy += ch - bottom;
                target_m_oy += ch - bottom;
            } else {
                target_c_oy = bottom - ch;
            }
        }
    } else {
        /* manual mode offsets */
        double min_x = 999999, min_y = 999999;
        if (config.keyboard_enabled) {
            if (config.keyboard_offset_x < min_x) min_x = config.keyboard_offset_x;
            if (config.keyboard_offset_y < min_y) min_y = config.keyboard_offset_y;
        }
        if (config.mouse_enabled) {
            if (config.mouse_offset_x < min_x) min_x = config.mouse_offset_x;
            if (config.mouse_offset_y < min_y) min_y = config.mouse_offset_y;
        }
        if (ctl) {
            if (config.controller_offset_x < min_x) min_x = config.controller_offset_x;
            if (config.controller_offset_y < min_y) min_y = config.controller_offset_y;
        }
        if (min_x > 99999) min_x = min_y = 0;  /* nothing enabled */
        target_kb_ox = config.keyboard_offset_x - min_x;
        target_kb_oy = config.keyboard_offset_y - min_y;
        target_m_ox = config.mouse_offset_x - min_x;
        target_m_oy = config.mouse_offset_y - min_y;
        target_c_ox = config.controller_offset_x - min_x;
        target_c_oy = config.controller_offset_y - min_y;
        
        config.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
        config.margin_left = (int)min_x;
        config.margin_top = (int)min_y;
        config.margin_right = 0;
        config.margin_bottom = 0;
        reapply_layer_surface();
    }
    
    double max_x = 0, max_y = 0;
    if (config.keyboard_enabled) {
        if (target_kb_ox + kb_w > max_x) max_x = target_kb_ox + kb_w;
        if (target_kb_oy + kb_h > max_y) max_y = target_kb_oy + kb_h;
    }
    if (config.mouse_enabled) {
        if (target_m_ox + mw > max_x) max_x = target_m_ox + mw;
        if (target_m_oy + mh > max_y) max_y = target_m_oy + mh;
    }
    if (ctl) {
        max_x = fmax(max_x, target_c_ox + cw);
        max_y = fmax(max_y, target_c_oy + ch);
    }
    
    if (max_x <= 0 || max_y <= 0) {
        resize_surface(1, 1);
        return;
    }
    
    int need_w = (int)ceil(max_x) + 4;
    int need_h = (int)ceil(max_y) + 4;
    resize_surface(need_w, need_h);
}

/* ── Render (Main Loop) ───────────────────────────────────── */
static void render_frame(void) {
    if (!app.configured) return;

    uint64_t now = now_usec();

    /* Update state snapshot for only the keys we track */
    bool any_change = false;
    for (int i = 0; i < num_tracked; i++) {
        int code = tracked_codes[i];
        bool cur = is_active(code, now);
        if (cur != prev_active_state[code]) any_change = true;
        last_active_state[code] = cur;
    }

    /* Skip render if nothing visual changed (optimization #6) */
    if (!any_change && !force_render) return;

    /* Pick a non-busy buffer (optimization #2: double buffering) */
    struct frame_buffer *fb = NULL;
    for (int i = 0; i < 2; i++) {
        if (!app.bufs[i].busy) { fb = &app.bufs[i]; break; }
    }
    if (!fb) {
        /* Both buffers busy: retry on release. prev state is left untouched
           so the retry still sees the change instead of skipping it. */
        render_dirty = true;
        return;
    }
    memcpy(prev_active_state, last_active_state, sizeof(prev_active_state));
    force_render = false;

    cairo_t *cr = fb->cr;

    /* clear to transparent */
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, config.color_bg[0], config.color_bg[1], config.color_bg[2], config.color_bg[3]);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    if (config.keyboard_enabled) {
        cairo_save(cr);
        cairo_translate(cr, target_kb_ox, target_kb_oy);
        cairo_scale(cr, config.scale, config.scale);
        render_all_keys(cr, now);
        cairo_restore(cr);
    }
    if (config.mouse_enabled) {
        cairo_save(cr);
        cairo_translate(cr, target_m_ox, target_m_oy);
        cairo_scale(cr, config.mouse_scale, config.mouse_scale);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

        /* Active fills */
        draw_mouse_lmb(cr); fill_and_stroke_active(cr, is_active(272, now));
        draw_mouse_rmb(cr); fill_and_stroke_active(cr, is_active(273, now));
        draw_mouse_wheel(cr); fill_and_stroke_active(cr, is_active(274, now));
        draw_side_btn1(cr); fill_and_stroke_active(cr, is_active(276, now));
        draw_side_btn2(cr); fill_and_stroke_active(cr, is_active(275, now));

        /* Outlines */
        cairo_set_source_rgba(cr, config.color_outline[0], config.color_outline[1], config.color_outline[2], config.color_outline[3]);
        cairo_set_line_width(cr, 2.0);
        draw_mouse_palm(cr); cairo_stroke(cr);
        draw_mouse_lmb(cr); cairo_stroke(cr);
        draw_mouse_rmb(cr); cairo_stroke(cr);
        draw_mouse_wheel(cr); cairo_stroke(cr);
        draw_side_btn1(cr); cairo_stroke(cr);
        draw_side_btn2(cr); cairo_stroke(cr);

        cairo_restore(cr);
    }
    if (controller_visible()) {
        cairo_save(cr);
        cairo_translate(cr, target_c_ox, target_c_oy);
        cairo_scale(cr, config.controller_scale, config.controller_scale);
        render_controller(cr, now);
        cairo_restore(cr);
    }

    cairo_surface_flush(fb->cairo_surface);

    wl_surface_attach(app.surface, fb->wl_buf, 0, 0);
    wl_surface_damage_buffer(app.surface, 0, 0, app.width, app.height);
    wl_surface_commit(app.surface);
    fb->busy = true;
    last_render_usec = now;
}

/* ── libinput interface ───────────────────────────────────── */
static int li_open_restricted(const char *path, int flags, void *data) {
    (void)data;
    int fd = open(path, flags);
    return fd < 0 ? -errno : fd;
}

static void li_close_restricted(int fd, void *data) {
    (void)data;
    close(fd);
}

static const struct libinput_interface li_iface = {
    .open_restricted  = li_open_restricted,
    .close_restricted = li_close_restricted,
};

/* ── libinput event processing ────────────────────────────── */
/* evdev codes (linux/input-event-codes.h) for the timer hotkeys */
#define KEY_A_CODE 30
#define KEY_S_CODE 31
#define KEY_F1_CODE 59
#define KEY_F2_CODE 60
#define KEY_LEFTMETA_CODE 125
#define KEY_RIGHTMETA_CODE 126
#define BTN_SIDE_CODE 275
static bool meta_down[2];
static uint64_t last_toggle_usec;

static void process_libinput_events(void) {
    libinput_dispatch(app.li);
    struct libinput_event *ev;
    bool need_render = false;

    while ((ev = libinput_get_event(app.li)) != NULL) {
        enum libinput_event_type type = libinput_event_get_type(ev);

        if (type == LIBINPUT_EVENT_KEYBOARD_KEY) {
            struct libinput_event_keyboard *kb =
                libinput_event_get_keyboard_event(ev);
            uint32_t code = libinput_event_keyboard_get_key(kb);
            enum libinput_key_state state =
                libinput_event_keyboard_get_key_state(kb);
            /* Use kernel event timestamp — avoids clock_gettime syscall */
            uint64_t t = libinput_event_keyboard_get_time_usec(kb);

            bool pressed = state == LIBINPUT_KEY_STATE_PRESSED;
            if (code == KEY_LEFTMETA_CODE) meta_down[0] = pressed;
            else if (code == KEY_RIGHTMETA_CODE) meta_down[1] = pressed;
            else if (pressed && config.timer_enabled) {
                bool meta = meta_down[0] || meta_down[1];
                if (code == KEY_F1_CODE) match_command("switch 1", t / 1000);
                else if (code == KEY_F2_CODE) match_command("switch 2", t / 1000);
                else if (meta && code == KEY_A_CODE) match_command("reset 1", t / 1000);
                else if (meta && code == KEY_S_CODE) match_command("reset 2", t / 1000);
            }

            if (code < MAX_KEYS) {
                if (state == LIBINPUT_KEY_STATE_PRESSED)
                    app.keys[code].last_press_usec = t;
                else
                    app.keys[code].last_release_usec = t;
                need_render = true;
            }
        } else if (type == LIBINPUT_EVENT_POINTER_BUTTON) {
            struct libinput_event_pointer *ptr =
                libinput_event_get_pointer_event(ev);
            uint32_t code = libinput_event_pointer_get_button(ptr);
            enum libinput_button_state state =
                libinput_event_pointer_get_button_state(ptr);
            uint64_t t = libinput_event_pointer_get_time_usec(ptr);

            /* Thumb (BTN_SIDE) toggles the active player; debounced against switch bounce */
            if (config.timer_enabled && code == BTN_SIDE_CODE &&
                state == LIBINPUT_BUTTON_STATE_PRESSED &&
                t - last_toggle_usec >= 100000) {
                last_toggle_usec = t;
                match_command("toggle", t / 1000);
            }

            if (code < MAX_KEYS) {
                if (state == LIBINPUT_BUTTON_STATE_PRESSED)
                    app.keys[code].last_press_usec = t;
                else
                    app.keys[code].last_release_usec = t;
                need_render = true;
            }
        }

        libinput_event_destroy(ev);
    }

    if (need_render)
        render_dirty = true;
}

/* ── IPC Socket ────────────────────────────────────────────── */
static int setup_socket(void) {
    const char *sock_path = inputvis_sock_path();
    unlink(sock_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) { perror("socket"); return -1; }

    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, sock_path, sizeof(addr.sun_path) - 1);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); close(fd); return -1;
    }
    chmod(sock_path, 0600);
    if (geteuid() != getuid()) chown(sock_path, getuid(), getgid()); /* legacy suid installs */
    if (listen(fd, 4) < 0) {
        perror("listen"); close(fd); unlink(sock_path); return -1;
    }
    return fd;
}

static void handle_ipc_command(int client_fd) {
    char buf[256] = {0};
    ssize_t n = read(client_fd, buf, sizeof(buf) - 1);
    if (n <= 0) { close(client_fd); return; }

    /* strip trailing newline */
    while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r')) buf[--n] = '\0';

    if (strcmp(buf, "stop") == 0) {
        const char *resp = "stopping\n";
        write(client_fd, resp, strlen(resp));
        app.should_close = 1;
    } else if (strcmp(buf, "status") == 0) {
        const char *resp = "running\n";
        write(client_fd, resp, strlen(resp));
    } else if (strcmp(buf, "reload") == 0) {
        load_config(NULL);
        timer_surface_update();
        pad_sync();
        build_tracked_keys();
        reapply_layer_surface();
        reconfigure_layout();
        force_render = true;
        render_frame();
        const char *resp = "ok\n";
        write(client_fd, resp, strlen(resp));
    } else if (strcmp(buf, "match status") == 0) {
        char t1[16], t2[16], resp[160];
        uint64_t now_ms = now_usec() / 1000;
        format_match_time(match_timer_elapsed_ms(&match.players[0], now_ms), t1);
        format_match_time(match_timer_elapsed_ms(&match.players[1], now_ms), t2);
        snprintf(resp, sizeof(resp), "P1: %s (%s) | P2: %s (%s) | active: %d | winner: %d\n",
                 match_player_state(0), t1, match_player_state(1), t2, match.active + 1, match.winner);
        write(client_fd, resp, strlen(resp));
    } else if (strncmp(buf, "match ", 6) == 0) {
        const char *resp = match_command(buf + 6, now_usec() / 1000) ? "ok\n" : "error: unknown match command\n";
        write(client_fd, resp, strlen(resp));
    } else if (strcmp(buf, "swap") == 0) {
        config.layout_swap = !config.layout_swap;
        force_render = true;
        render_frame();
        const char *resp = "ok\n";
        write(client_fd, resp, strlen(resp));
    } else if (strncmp(buf, "set ", 4) == 0) {
        char *args = buf + 4;
        char *space = strchr(args, ' ');
        if (space) {
            *space = '\0';
            char *key = args;
            char *val = space + 1;
            if (strcmp(key, "keyboard") == 0) {
                config.keyboard_enabled = (strcmp(val, "on") == 0);
            } else if (strcmp(key, "mouse") == 0) {
                config.mouse_enabled = (strcmp(val, "on") == 0);
            } else if (strcmp(key, "color-active") == 0 || strcmp(key, "color_active") == 0) {
                parse_hex_color(val, config.color_active);
            } else if (strcmp(key, "color-outline") == 0 || strcmp(key, "color_outline") == 0) {
                parse_hex_color(val, config.color_outline);
            } else if (strcmp(key, "color-text") == 0 || strcmp(key, "color_text") == 0) {
                parse_hex_color(val, config.color_text);
            } else if (strcmp(key, "layout_mode") == 0) {
                strncpy(config.layout_mode, val, sizeof(config.layout_mode)-1);
            } else if (strcmp(key, "keyboard_offset_x") == 0) {
                config.keyboard_offset_x = atof(val);
            } else if (strcmp(key, "keyboard_offset_y") == 0) {
                config.keyboard_offset_y = atof(val);
            } else if (strcmp(key, "mouse_offset_x") == 0) {
                config.mouse_offset_x = atof(val);
            } else if (strcmp(key, "mouse_offset_y") == 0) {
                config.mouse_offset_y = atof(val);
            } else if (strcmp(key, "controller") == 0) {
                config.controller_mode = parse_controller_mode(val);
                pad_sync();
            } else if (strcmp(key, "controller_scale") == 0) {
                config.controller_scale = atof(val);
            } else if (strcmp(key, "controller_offset_x") == 0) {
                config.controller_offset_x = atof(val);
            } else if (strcmp(key, "controller_offset_y") == 0) {
                config.controller_offset_y = atof(val);
            } else if (strcmp(key, "controller_swap_xy") == 0) {
                config.controller_swap_xy = (strcmp(val, "on") == 0 || strcmp(val, "true") == 0);
            } else if (strncmp(key, "timer_", 6) == 0) {
                if (strcmp(key, "timer_enabled") == 0) config.timer_enabled = (strcmp(val, "on") == 0 || strcmp(val, "true") == 0);
                else if (strcmp(key, "timer_offset_x") == 0) config.timer_offset_x = atoi(val);
                else if (strcmp(key, "timer_offset_y") == 0) config.timer_offset_y = atoi(val);
                else if (strcmp(key, "timer_scale") == 0) config.timer_scale = atof(val);
                else if (strcmp(key, "timer_font_size") == 0) config.timer_font_size = atof(val);
                timer_surface_update();
            } else if (strcmp(key, "position") == 0) {
                config.anchor = 0;
                if (strstr(val, "bottom")) config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
                if (strstr(val, "top"))    config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
                if (strstr(val, "left"))   config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
                if (strstr(val, "right"))  config.anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
            }
            reconfigure_layout();
            force_render = true;
            render_frame();
            const char *resp = "ok\n";
            write(client_fd, resp, strlen(resp));
        } else {
            const char *resp = "error: set requires key and value\n";
            write(client_fd, resp, strlen(resp));
        }
    } else {
        const char *resp = "error: unknown command\n";
        write(client_fd, resp, strlen(resp));
    }
    close(client_fd);
}

static void handle_ipc_accept(void) {
    int client = accept(app.sock_fd, NULL, NULL);
    if (client < 0) return;
    handle_ipc_command(client);
}

/* ── Main ─────────────────────────────────────────────────── */
int main(int argc, char **argv) {
    load_config(argc > 1 ? argv[1] : NULL);
    build_tracked_keys();

    memset(&app, 0, sizeof(app));
    for (int i = 0; i < 2; i++) app.bufs[i].fd = -1;
    app.sock_fd = -1;
    app.width = config.width;
    app.height = config.height;

    /* signals */
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = { .sa_handler = sig_handler };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* wayland connect */
    app.display = wl_display_connect(NULL);
    if (!app.display) {
        fprintf(stderr, "Failed to connect to Wayland display\n");
        return 1;
    }

    app.registry = wl_display_get_registry(app.display);
    wl_registry_add_listener(app.registry, &registry_listener, NULL);
    wl_display_roundtrip(app.display);

    if (!app.compositor || !app.shm || !app.layer_shell) {
        fprintf(stderr, "Missing required Wayland globals%s%s%s\n",
            app.compositor ? "" : " [wl_compositor]",
            app.shm ? "" : " [wl_shm]",
            app.layer_shell ? "" : " [zwlr_layer_shell_v1]");
        return 1;
    }

    /* create surface + layer surface */
    app.surface = wl_compositor_create_surface(app.compositor);
    app.layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        app.layer_shell, app.surface, NULL,
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "inputvis");

    zwlr_layer_surface_v1_set_size(app.layer_surface, config.width, config.height);
    zwlr_layer_surface_v1_set_anchor(app.layer_surface, config.anchor);
    zwlr_layer_surface_v1_set_margin(app.layer_surface, config.margin_top, config.margin_right, config.margin_bottom, config.margin_left);
    zwlr_layer_surface_v1_set_exclusive_zone(app.layer_surface, -1);
    zwlr_layer_surface_v1_set_keyboard_interactivity(app.layer_surface,
        ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    zwlr_layer_surface_v1_add_listener(app.layer_surface,
        &layer_surface_listener, NULL);

    /* Set empty input region for click-through */
    struct wl_region *input_region = wl_compositor_create_region(app.compositor);
    wl_surface_set_input_region(app.surface, input_region);
    wl_region_destroy(input_region);

    wl_surface_commit(app.surface);
    timer_surface_update();
    wl_display_roundtrip(app.display);

    /* libinput setup */
    app.udev = udev_new();
    if (!app.udev) {
        fprintf(stderr, "Failed to create udev context\n");
        return 1;
    }

    app.li = libinput_udev_create_context(&li_iface, NULL, app.udev);
    if (!app.li) {
        fprintf(stderr, "Failed to create libinput context\n");
        return 1;
    }
    const char *seat = getenv("XDG_SEAT");
    if (libinput_udev_assign_seat(app.li, seat && *seat ? seat : "seat0") != 0) {
        fprintf(stderr, "Failed to assign libinput seat '%s'\n", seat && *seat ? seat : "seat0");
        return 1;
    }

    /* ipc socket */
    app.sock_fd = setup_socket();
    if (app.sock_fd < 0) {
        fprintf(stderr, "Warning: IPC socket unavailable\n");
    }

    /* main event loop */
    pad_sync();

    /* fixed slots: wayland, libinput, ipc, hotplug (fd -1 = ignored by poll), then pads */
    struct pollfd fds[4 + MAX_PADS] = {
        { .fd = wl_display_get_fd(app.display), .events = POLLIN },
        { .fd = libinput_get_fd(app.li),         .events = POLLIN },
        { .fd = app.sock_fd,                     .events = POLLIN },
    };

    while (!app.should_close) {

        uint64_t now = now_usec();
        int timeout_ms = -1;

        /* Check only tracked keys for state changes and timeouts */
        bool need_render = false;
        for (int i = 0; i < num_tracked; i++) {
            int code = tracked_codes[i];
            bool act = is_active(code, now);
            if (act != last_active_state[code])
                need_render = true;
            if (act && app.keys[code].last_release_usec > app.keys[code].last_press_usec) {
                uint64_t expires = app.keys[code].last_release_usec + config.time_threshold;
                if (expires > now) {
                    int t = (int)((expires - now + 999) / 1000);
                    if (timeout_ms == -1 || t < timeout_ms)
                        timeout_ms = t;
                }
            }
        }

        /* Timer surface: redraw at most every RENDER_INTERVAL_USEC while a clock runs */
        if (tmr.surface && (match_running() || tmr.dirty)) {
            uint64_t since = now - tmr.last_render_usec;
            if (since >= RENDER_INTERVAL_USEC) {
                render_timer(now);
                since = 0;
            }
            if (match_running() || tmr.dirty) {
                int t = (int)((RENDER_INTERVAL_USEC - since + 999) / 1000);
                if (timeout_ms == -1 || t < timeout_ms) timeout_ms = t;
            }
        }

        if (need_render || render_dirty) {
            /* Throttle: render at most once per RENDER_INTERVAL_USEC */
            if (now - last_render_usec >= RENDER_INTERVAL_USEC) {
                render_dirty = false;
                render_frame();
            } else {
                /* Schedule render when throttle interval expires */
                int t = (int)((RENDER_INTERVAL_USEC - (now - last_render_usec) + 999) / 1000);
                if (t < 1) t = 1;
                if (timeout_ms == -1 || t < timeout_ms)
                    timeout_ms = t;
            }
        }

        /* Flush with deadlock prevention (optimization #1).
         * If the compositor's socket buffer is full, wl_display_flush returns
         * -1/EAGAIN. We must NOT block on poll(POLLIN) in that case — instead
         * add POLLOUT so poll wakes us when the socket becomes writable. */
        fds[0].events = POLLIN;
        if (wl_display_flush(app.display) < 0) {
            if (errno == EAGAIN)
                fds[0].events |= POLLOUT;
            else
                break;  /* fatal Wayland connection error */
        }

        fds[3] = (struct pollfd){ .fd = pad_mon ? udev_monitor_get_fd(pad_mon) : -1, .events = POLLIN };
        int polled_pads = num_pads;
        for (int i = 0; i < polled_pads; i++)
            fds[4 + i] = (struct pollfd){ .fd = pads[i].fd, .events = POLLIN };

        if (poll(fds, 4 + polled_pads, timeout_ms) < 0) {
            if (errno == EINTR) continue;
            break;
        }

        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            if (wl_display_dispatch(app.display) < 0) break;
        }
        /* POLLOUT: socket writable again — flush retried at top of next iteration */
        if (fds[1].revents & POLLIN) {
            process_libinput_events();
        }
        /* reverse: pad_close() moves the last pad into the closed slot */
        for (int i = polled_pads - 1; i >= 0; i--)
            if (fds[4 + i].revents & (POLLIN | POLLHUP | POLLERR)) pad_read(i);
        if (fds[3].revents & POLLIN) pad_hotplug();
        if (fds[2].revents & POLLIN) {
            handle_ipc_accept();
        }
    }

    /* cleanup */
    if (app.sock_fd >= 0) { close(app.sock_fd); unlink(inputvis_sock_path()); }
    timer_surface_destroy();
    while (num_pads) close(pads[--num_pads].fd);
    if (pad_mon) udev_monitor_unref(pad_mon);
    for (int i = 0; i < 2; i++)
        destroy_frame_buffer(&app.bufs[i]);
    if (app.layer_surface) zwlr_layer_surface_v1_destroy(app.layer_surface);
    if (app.surface) wl_surface_destroy(app.surface);
    if (app.li) libinput_unref(app.li);
    if (app.udev) udev_unref(app.udev);
    if (app.layer_shell) zwlr_layer_shell_v1_destroy(app.layer_shell);
    if (app.shm) wl_shm_destroy(app.shm);
    if (app.compositor) wl_compositor_destroy(app.compositor);
    if (app.registry) wl_registry_destroy(app.registry);
    if (app.display) wl_display_disconnect(app.display);

    return 0;
}
