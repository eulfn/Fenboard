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

/* ── Constants & Configuration ─────────────────────────────── */
#define MAX_KEYS 768
#define SOCK_PATH "/tmp/inputvis.sock"

struct key_state {
    uint64_t last_press_usec;
    uint64_t last_release_usec;
};

static double target_kb_ox = 0;
static double target_kb_oy = 0;
static double target_m_ox = 0;
static double target_m_oy = 0;
static double current_kb_ox = 0;
static double current_kb_oy = 0;
static double current_m_ox = 0;
static double current_m_oy = 0;
static bool first_layout = true;

static void reconfigure_layout(void);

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
    uint64_t threshold_life;

    double color_active[4];
    double color_inactive[4];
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
    config.threshold_life = 150000;
    parse_hex_color("fde047dd", config.color_active);
    parse_hex_color("00000000", config.color_inactive);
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
        const char *xdg = getenv("XDG_CONFIG_HOME");
        if (xdg) snprintf(actual_path, sizeof(actual_path), "%s/inputvis/config.ini", xdg);
        else {
            const char *home = getenv("HOME");
            if (home) snprintf(actual_path, sizeof(actual_path), "%s/.config/inputvis/config.ini", home);
        }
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
        else if (strcmp(key, "threshold_life") == 0) config.threshold_life = strtoull(val, NULL, 10);
        else if (strcmp(key, "color_active") == 0) parse_hex_color(val, config.color_active);
        else if (strcmp(key, "color_inactive") == 0) parse_hex_color(val, config.color_inactive);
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
    size_t                   shm_size;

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
    fb->fd = create_shm_file(app.shm_size);
    if (fb->fd < 0) return false;

    fb->data = mmap(NULL, app.shm_size, PROT_READ | PROT_WRITE,
                    MAP_SHARED, fb->fd, 0);
    if (fb->data == MAP_FAILED) {
        close(fb->fd);
        fb->fd = -1;
        return false;
    }

    struct wl_shm_pool *pool = wl_shm_create_pool(app.shm, fb->fd, (int32_t)app.shm_size);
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
    if (fb->data && fb->data != MAP_FAILED) { munmap(fb->data, app.shm_size); fb->data = NULL; }
    if (fb->fd >= 0) { close(fb->fd); fb->fd = -1; }
    fb->busy = false;
}

static bool create_buffers(int w, int h) {
    int stride = w * 4;
    app.shm_size = (size_t)(stride * h);

    for (int i = 0; i < 2; i++) {
        if (!init_frame_buffer(&app.bufs[i], w, h, stride)) {
            fprintf(stderr, "Failed to create shm buffer %d\n", i);
            /* Clean up any already-created buffer */
            if (i > 0) destroy_frame_buffer(&app.bufs[0]);
            return false;
        }
    }
    return true;
}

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

static int tracked_codes[32];
static int num_tracked = 0;
static bool render_dirty = false;
static uint64_t last_render_usec = 0;
#define RENDER_INTERVAL_USEC 16000  /* ~60fps cap */

static void build_tracked_keys(void) {
    num_tracked = 0;
    for (int i = 0; i < config.num_keys && num_tracked < 32; i++) {
        if (config.keys[i].scancode < MAX_KEYS)
            tracked_codes[num_tracked++] = config.keys[i].scancode;
    }
    int mouse_btns[] = {272, 273, 274, 275, 276};
    for (int i = 0; i < 5 && num_tracked < 32; i++) {
        if (mouse_btns[i] < MAX_KEYS)
            tracked_codes[num_tracked++] = mouse_btns[i];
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

/* ── Manual mode: compute bounds and auto-resize surface ─── */
static void reconfigure_layout(void) {
    if (!app.configured) return;
    target_kb_ox = 0;
    target_kb_oy = 0;
    target_m_ox = 0;
    target_m_oy = 0;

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
        target_kb_ox = config.keyboard_offset_x - min_x;
        target_kb_oy = config.keyboard_offset_y - min_y;
        target_m_ox = config.mouse_offset_x - min_x;
        target_m_oy = config.mouse_offset_y - min_y;
        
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
    
    if (max_x <= 0 || max_y <= 0) {
        resize_surface(1, 1);
        return;
    }
    
    if (first_layout) {
        current_kb_ox = target_kb_ox;
        current_kb_oy = target_kb_oy;
        current_m_ox = target_m_ox;
        current_m_oy = target_m_oy;
        first_layout = false;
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
    memcpy(prev_active_state, last_active_state, sizeof(prev_active_state));
    force_render = false;

    /* Pick a non-busy buffer (optimization #2: double buffering) */
    struct frame_buffer *fb = NULL;
    for (int i = 0; i < 2; i++) {
        if (!app.bufs[i].busy) { fb = &app.bufs[i]; break; }
    }
    if (!fb) {
        /* Both buffers busy — compositor hasn't released either yet.
           Skip this frame; render_dirty stays true for next attempt. */
        render_dirty = true;
        return;
    }

    cairo_t *cr = fb->cr;

    /* clear to transparent */
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, config.color_bg[0], config.color_bg[1], config.color_bg[2], config.color_bg[3]);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    current_kb_ox = target_kb_ox;
    current_kb_oy = target_kb_oy;
    current_m_ox = target_m_ox;
    current_m_oy = target_m_oy;

    if (config.keyboard_enabled) {
        cairo_save(cr);
        if (current_kb_ox != 0 || current_kb_oy != 0) {
            cairo_translate(cr, current_kb_ox, current_kb_oy);
        }
        cairo_scale(cr, config.scale, config.scale);
        render_all_keys(cr, now);
        cairo_restore(cr);
    }
    if (config.mouse_enabled) {
        cairo_save(cr);
        cairo_translate(cr, current_m_ox, current_m_oy);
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
    unlink(SOCK_PATH);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) { perror("socket"); return -1; }

    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, SOCK_PATH, sizeof(addr.sun_path) - 1);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); close(fd); return -1;
    }
    chmod(SOCK_PATH, 0666);
    if (listen(fd, 4) < 0) {
        perror("listen"); close(fd); unlink(SOCK_PATH); return -1;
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
        build_tracked_keys();
        reapply_layer_surface();
        reconfigure_layout();
        force_render = true;
        render_frame();
        const char *resp = "ok\n";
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
    libinput_udev_assign_seat(app.li, "seat0");

    /* ipc socket */
    app.sock_fd = setup_socket();
    if (app.sock_fd < 0) {
        fprintf(stderr, "Warning: IPC socket unavailable\n");
    }

    /* main event loop */
    struct pollfd fds[3] = {
        { .fd = wl_display_get_fd(app.display), .events = POLLIN },
        { .fd = libinput_get_fd(app.li),         .events = POLLIN },
        { .fd = app.sock_fd,                     .events = POLLIN },
    };
    int nfds = app.sock_fd >= 0 ? 3 : 2;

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
                    int t = (int)((expires - now) / 1000);
                    if (timeout_ms == -1 || t < timeout_ms)
                        timeout_ms = t;
                }
            }
        }

        if (need_render || render_dirty) {
            /* Throttle: render at most once per RENDER_INTERVAL_USEC */
            if (now - last_render_usec >= RENDER_INTERVAL_USEC) {
                render_dirty = false;
                render_frame();
            } else {
                /* Schedule render when throttle interval expires */
                int t = (int)((RENDER_INTERVAL_USEC - (now - last_render_usec)) / 1000);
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

        if (poll(fds, nfds, timeout_ms) < 0) {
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
        if (nfds > 2 && (fds[2].revents & POLLIN)) {
            handle_ipc_accept();
        }
    }

    /* cleanup */
    if (app.sock_fd >= 0) { close(app.sock_fd); unlink(SOCK_PATH); }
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
