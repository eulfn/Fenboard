#include <gtk/gtk.h>
#include <adwaita.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "config_parser.h"

extern char *get_config_path(void);
extern void send_command(const char *cmd, char *out_resp, size_t max_len);

/* ── State ── */
static struct fenboard_config cfg;
static gboolean initializing = TRUE;
static gboolean suppress_spin = FALSE;
static AdwToastOverlay *toast_overlay;

/* Position presets: label, anchor, margin_left, margin_right, margin_top, margin_bottom */
typedef struct { const char *label; const char *anchor; int ml,mr,mt,mb; } Preset;
static const Preset presets[] = {
    {"Top-Left",     "top-left",    18,0,18,0},
    {"Center-Left",  "left",        18,0,0,0},
    {"Center-Left (Upper)",  "bottom-left", 18,0,0,550},
    {"Center-Left (Lower)",  "bottom-left", 18,0,0,218},
    {"Bottom-Left",  "bottom-left", 38,0,0,18},
    {"Top-Right",    "top-right",   0,18,18,0},
    {"Center-Right", "right",       0,18,0,0},
    {"Center-Right (Upper)", "bottom-right", 0,18,0,550},
    {"Center-Right (Lower)", "bottom-right", 0,18,0,218},
    {"Bottom-Right", "bottom-right",0,18,0,18},
};
#define NUM_PRESETS 10

/* Dynamic groups */
static GtkWidget *auto_group_w;
static GtkWidget *manual_group_w;

/* Drag preview state */
static GtkWidget *drag_area;
static GtkSpinButton *sp_kx, *sp_ky, *sp_mx, *sp_my;

#define KB_W 204.0
#define KB_H 189.0
#define MOUSE_W 90.0
#define MOUSE_H 110.0

static struct {
    double kb_x, kb_y, mx, my;
    int target; /* 0=none 1=kb 2=mouse */
    double ox, oy; /* original pos at drag start (in absolute screen coords) */
    
    int monitor_w, monitor_h;
    double scale;
} ds;

/* ── Helpers ── */
static void show_toast(const char *m) {
    adw_toast_overlay_add_toast(toast_overlay, adw_toast_new(m));
}

static void save_and_reload(void) {
    if (initializing) return;
    config_write(get_config_path(), &cfg);
    char r[64]; send_command("reload", r, sizeof(r));
    if (!r[0]) show_toast("Config saved (overlay not running)");
}

static void hex_to_rgba(const char *h, GdkRGBA *c) {
    c->red=c->green=c->blue=c->alpha=1.0;
    if(!h||strlen(h)!=8) return;
    unsigned r,g,b,a;
    if(sscanf(h,"%02x%02x%02x%02x",&r,&g,&b,&a)==4){
        c->red=r/255.0; c->green=g/255.0; c->blue=b/255.0; c->alpha=a/255.0;
    }
}

static void rgba_to_hex(const GdkRGBA *c, char *h) {
    snprintf(h,9,"%02x%02x%02x%02x",(unsigned)(c->red*255),
        (unsigned)(c->green*255),(unsigned)(c->blue*255),(unsigned)(c->alpha*255));
}

/* ── Drag Preview ── */
static void draw_rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x+w-r, y+r, r, -G_PI/2, 0);
    cairo_arc(cr, x+w-r, y+h-r, r, 0, G_PI/2);
    cairo_arc(cr, x+r, y+h-r, r, G_PI/2, G_PI);
    cairo_arc(cr, x+r, y+r, r, G_PI, 3*G_PI/2);
    cairo_close_path(cr);
}

static void draw_preview(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer d) {
    (void)area; (void)d;
    /* Dark background */
    cairo_set_source_rgba(cr, 0.10, 0.10, 0.12, 1);
    cairo_paint(cr);

    /* Monitor Screen Border */
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.05);
    cairo_rectangle(cr, 0, 0, ds.monitor_w * ds.scale, ds.monitor_h * ds.scale);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.3);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    cairo_select_font_face(cr, "Inter", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);

    const char *kv = config_get(&cfg, "keyboard");
    gboolean kb_on = (!kv || strcmp(kv,"on")==0);
    const char *mv = config_get(&cfg, "mouse");
    gboolean m_on = (!mv || strcmp(mv,"on")==0);

    double true_kb_scale = config_get(&cfg, "scale") ? atof(config_get(&cfg, "scale")) : 1.3;
    double true_m_scale = config_get(&cfg, "mouse_scale") ? atof(config_get(&cfg, "mouse_scale")) : 1.3;

    if (kb_on) {
        draw_rounded_rect(cr, ds.kb_x * ds.scale, ds.kb_y * ds.scale, (KB_W * true_kb_scale) * ds.scale, (KB_H * true_kb_scale) * ds.scale, 4);
        cairo_set_source_rgba(cr, 0.15, 0.35, 0.75, 0.8);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 0.3, 0.55, 1.0, 0.9);
        cairo_set_line_width(cr, 1); cairo_stroke(cr);
        cairo_set_source_rgba(cr, 1,1,1,0.85);
        cairo_set_font_size(cr, 10);
        cairo_move_to(cr, (ds.kb_x + (KB_W*true_kb_scale)/2)*ds.scale - 20, (ds.kb_y + (KB_H*true_kb_scale)/2)*ds.scale + 3);
        cairo_show_text(cr, "KB");
    }
    if (m_on) {
        draw_rounded_rect(cr, ds.mx * ds.scale, ds.my * ds.scale, (MOUSE_W * true_m_scale) * ds.scale, (MOUSE_H * true_m_scale) * ds.scale, 4);
        cairo_set_source_rgba(cr, 0.75, 0.35, 0.15, 0.8);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 1.0, 0.55, 0.3, 0.9);
        cairo_set_line_width(cr, 1); cairo_stroke(cr);
        cairo_set_source_rgba(cr, 1,1,1,0.85);
        cairo_set_font_size(cr, 10);
        cairo_move_to(cr, (ds.mx + (MOUSE_W*true_m_scale)/2)*ds.scale - 12, (ds.my + (MOUSE_H*true_m_scale)/2)*ds.scale + 3);
        cairo_show_text(cr, "M");
    }
}

static void on_drag_begin(GtkGestureDrag *g, double x, double y, gpointer d) {
    (void)g; (void)d;
    ds.target = 0;
    
    double true_kb_scale = config_get(&cfg, "scale") ? atof(config_get(&cfg, "scale")) : 1.3;
    double true_m_scale = config_get(&cfg, "mouse_scale") ? atof(config_get(&cfg, "mouse_scale")) : 1.3;
    
    double kx = ds.kb_x * ds.scale, ky = ds.kb_y * ds.scale;
    double kw = (KB_W * true_kb_scale) * ds.scale, kh = (KB_H * true_kb_scale) * ds.scale;
    double mx = ds.mx * ds.scale, my = ds.my * ds.scale;
    double mw = (MOUSE_W * true_m_scale) * ds.scale, mh = (MOUSE_H * true_m_scale) * ds.scale;
    
    /* Hit test: keyboard first, then mouse */
    if (x >= kx && x <= kx+kw && y >= ky && y <= ky+kh) {
        ds.target = 1; ds.ox = ds.kb_x; ds.oy = ds.kb_y;
    } else if (x >= mx && x <= mx+mw && y >= my && y <= my+mh) {
        ds.target = 2; ds.ox = ds.mx; ds.oy = ds.my;
    }
}

static void on_drag_update(GtkGestureDrag *g, double dx, double dy, gpointer d) {
    (void)g; (void)d;
    if (ds.target == 0) return;
    
    double true_kb_scale = config_get(&cfg, "scale") ? atof(config_get(&cfg, "scale")) : 1.3;
    double true_m_scale = config_get(&cfg, "mouse_scale") ? atof(config_get(&cfg, "mouse_scale")) : 1.3;
    
    double kw = KB_W * true_kb_scale;
    double kh = KB_H * true_kb_scale;
    double mw = MOUSE_W * true_m_scale;
    double mh = MOUSE_H * true_m_scale;
    
    if (ds.target == 1) {
        double nx = fmax(0, fmin(ds.monitor_w - kw, ds.ox + (dx / ds.scale)));
        double ny = fmax(0, fmin(ds.monitor_h - kh, ds.oy + (dy / ds.scale)));
        
        /* Collision against mouse */
        if (nx < ds.mx + mw && nx + kw > ds.mx && ny < ds.my + mh && ny + kh > ds.my) {
            double p_left = (nx + kw) - ds.mx;
            double p_right = (ds.mx + mw) - nx;
            double p_top = (ny + kh) - ds.my;
            double p_bottom = (ds.my + mh) - ny;
            
            double min_p = fmin(fmin(p_left, p_right), fmin(p_top, p_bottom));
            
            if (min_p == p_left) nx = ds.mx - kw;
            else if (min_p == p_right) nx = ds.mx + mw;
            else if (min_p == p_top) ny = ds.my - kh;
            else ny = ds.my + mh;
            
            nx = fmax(0, fmin(ds.monitor_w - kw, nx));
            ny = fmax(0, fmin(ds.monitor_h - kh, ny));
        }
        ds.kb_x = nx;
        ds.kb_y = ny;
    } else {
        double nx = fmax(0, fmin(ds.monitor_w - mw, ds.ox + (dx / ds.scale)));
        double ny = fmax(0, fmin(ds.monitor_h - mh, ds.oy + (dy / ds.scale)));
        
        /* Collision against keyboard */
        if (nx < ds.kb_x + kw && nx + mw > ds.kb_x && ny < ds.kb_y + kh && ny + mh > ds.kb_y) {
            double p_left = (nx + mw) - ds.kb_x;
            double p_right = (ds.kb_x + kw) - nx;
            double p_top = (ny + mh) - ds.kb_y;
            double p_bottom = (ds.kb_y + kh) - ny;
            
            double min_p = fmin(fmin(p_left, p_right), fmin(p_top, p_bottom));
            
            if (min_p == p_left) nx = ds.kb_x - mw;
            else if (min_p == p_right) nx = ds.kb_x + kw;
            else if (min_p == p_top) ny = ds.kb_y - mh;
            else ny = ds.kb_y + kh;
            
            nx = fmax(0, fmin(ds.monitor_w - mw, nx));
            ny = fmax(0, fmin(ds.monitor_h - mh, ny));
        }
        ds.mx = nx;
        ds.my = ny;
    }

    suppress_spin = TRUE;
    if (ds.target == 1) {
        gtk_spin_button_set_value(sp_kx, ds.kb_x);
        gtk_spin_button_set_value(sp_ky, ds.kb_y);
    } else {
        gtk_spin_button_set_value(sp_mx, ds.mx);
        gtk_spin_button_set_value(sp_my, ds.my);
    }
    suppress_spin = FALSE;
    gtk_widget_queue_draw(drag_area);
    
    /* Live update overlay without writing to disk 60 times a second */
    static gint64 last_update = 0;
    gint64 now = g_get_monotonic_time();
    if (now - last_update > 16000) {
        char cmd[64], resp[64];
        if (ds.target == 1) {
            snprintf(cmd, sizeof(cmd), "set keyboard_offset_x %.0f", ds.kb_x); send_command(cmd, resp, sizeof(resp));
            snprintf(cmd, sizeof(cmd), "set keyboard_offset_y %.0f", ds.kb_y); send_command(cmd, resp, sizeof(resp));
        } else {
            snprintf(cmd, sizeof(cmd), "set mouse_offset_x %.0f", ds.mx); send_command(cmd, resp, sizeof(resp));
            snprintf(cmd, sizeof(cmd), "set mouse_offset_y %.0f", ds.my); send_command(cmd, resp, sizeof(resp));
        }
        last_update = now;
    }
}

static void on_drag_end(GtkGestureDrag *g, double dx, double dy, gpointer d) {
    (void)g; (void)dx; (void)dy; (void)d;
    if (ds.target == 0) return;
    char buf[32];
    if (ds.target == 1) {
        snprintf(buf, sizeof(buf), "%.0f", ds.kb_x); config_set(&cfg, "keyboard_offset_x", buf);
        snprintf(buf, sizeof(buf), "%.0f", ds.kb_y); config_set(&cfg, "keyboard_offset_y", buf);
    } else {
        snprintf(buf, sizeof(buf), "%.0f", ds.mx); config_set(&cfg, "mouse_offset_x", buf);
        snprintf(buf, sizeof(buf), "%.0f", ds.my); config_set(&cfg, "mouse_offset_y", buf);
    }
    save_and_reload();
    ds.target = 0;
}

/* ── Widget Callbacks ── */
static void on_master_toggle(GtkSwitch *sw, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    if (initializing) return;
    if (gtk_switch_get_active(sw)) {
        if (system("inputvis &") != 0) {
            show_toast("Failed to start overlay");
            gtk_switch_set_active(sw, FALSE);
        }
    } else { send_command("stop", NULL, 0); }
}

static const char *const controller_modes[] = {"off", "auto", "on"};

static void on_controller_changed(AdwComboRow *combo, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    if (initializing) return;
    guint idx = adw_combo_row_get_selected(combo);
    if (idx > 2) return;
    config_set(&cfg, "controller", controller_modes[idx]);
    save_and_reload();
}

static void on_timer_toggle(GtkSwitch *sw, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    if (initializing) return;
    config_set(&cfg, "timer_enabled", gtk_switch_get_active(sw) ? "on" : "off");
    save_and_reload();
}

static void on_kb_toggle(GtkSwitch *sw, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    config_set(&cfg, "keyboard", gtk_switch_get_active(sw) ? "on" : "off");
    save_and_reload();
    if (drag_area) gtk_widget_queue_draw(drag_area);
}

static void on_mouse_toggle(GtkSwitch *sw, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    config_set(&cfg, "mouse", gtk_switch_get_active(sw) ? "on" : "off");
    save_and_reload();
    if (drag_area) gtk_widget_queue_draw(drag_area);
}

static void on_position_changed(AdwComboRow *combo, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    if (initializing) return;
    guint idx = adw_combo_row_get_selected(combo);
    if (idx >= NUM_PRESETS) return;
    const Preset *pr = &presets[idx];
    config_set(&cfg, "anchor", pr->anchor);
    char b[16];
    snprintf(b,sizeof(b),"%d",pr->ml); config_set(&cfg,"margin_left",b);
    snprintf(b,sizeof(b),"%d",pr->mr); config_set(&cfg,"margin_right",b);
    snprintf(b,sizeof(b),"%d",pr->mt); config_set(&cfg,"margin_top",b);
    snprintf(b,sizeof(b),"%d",pr->mb); config_set(&cfg,"margin_bottom",b);
    save_and_reload();
}

static void on_mode_changed(AdwComboRow *combo, GParamSpec *p, gpointer u) {
    (void)p; (void)u;
    if (initializing) return;
    guint idx = adw_combo_row_get_selected(combo);
    const char *mode = (idx == 0) ? "auto" : "manual";
    config_set(&cfg, "layout_mode", mode);
    gtk_widget_set_visible(auto_group_w, idx == 0);
    gtk_widget_set_visible(manual_group_w, idx == 1);
    save_and_reload();
}

static void on_swap(GtkButton *b, gpointer u) {
    (void)b; (void)u;
    const char *v = config_get(&cfg, "layout_swap");
    bool swapped = (v && (strcmp(v, "true") == 0 || strcmp(v, "on") == 0));
    config_set(&cfg, "layout_swap", swapped ? "false" : "true");
    save_and_reload();
}

static void on_spin(GtkSpinButton *spin, gpointer key) {
    if (initializing || suppress_spin) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "%.0f", gtk_spin_button_get_value(spin));
    config_set(&cfg, (const char *)key, buf);
    /* Sync drag state */
    ds.kb_x = gtk_spin_button_get_value(sp_kx);
    ds.kb_y = gtk_spin_button_get_value(sp_ky);
    ds.mx = gtk_spin_button_get_value(sp_mx);
    ds.my = gtk_spin_button_get_value(sp_my);
    if (drag_area) gtk_widget_queue_draw(drag_area);
    save_and_reload();
}

static void on_float_spin(GtkSpinButton *sp, gpointer u) {
    if (initializing || suppress_spin) return;
    char b[32]; snprintf(b, sizeof(b), "%.2f", gtk_spin_button_get_value(sp));
    config_set(&cfg, (const char *)u, b);
    save_and_reload();
    if (drag_area) {
        gtk_widget_queue_draw(drag_area);
    }
}

static void on_color(GtkColorDialogButton *btn, GParamSpec *p, gpointer key) {
    (void)p;
    if (initializing) return;
    const GdkRGBA *rgba = gtk_color_dialog_button_get_rgba(btn);
    char hex[9]; rgba_to_hex(rgba, hex);
    config_set(&cfg, (const char *)key, hex);
    save_and_reload();
}

/* ── Helper: create color row ── */
static void add_color_row(AdwPreferencesGroup *grp, const char *title, const char *key, const char *def) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    GtkColorDialog *dlg = gtk_color_dialog_new();
    gtk_color_dialog_set_with_alpha(dlg, TRUE);
    GtkWidget *btn = gtk_color_dialog_button_new(dlg);
    gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
    const char *v = config_get(&cfg, key);
    GdkRGBA c; hex_to_rgba(v ? v : def, &c);
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(btn), &c);
    g_signal_connect(btn, "notify::rgba", G_CALLBACK(on_color), (gpointer)key);
    adw_action_row_add_suffix(row, btn);
    adw_preferences_group_add(grp, GTK_WIDGET(row));
}

/* ── Helper: create spin row ── */
static GtkSpinButton *add_spin_row(AdwPreferencesGroup *grp, const char *title, const char *key, double def) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    /* Allow large absolute screen coordinates */
    GtkWidget *spin = gtk_spin_button_new_with_range(0, 5000, 1);
    gtk_widget_set_valign(spin, GTK_ALIGN_CENTER);
    const char *v = config_get(&cfg, key);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), v ? atof(v) : def);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_spin), (gpointer)key);
    adw_action_row_add_suffix(row, spin);
    adw_preferences_group_add(grp, GTK_WIDGET(row));
    return GTK_SPIN_BUTTON(spin);
}

static GtkSpinButton *add_float_spin_row(AdwPreferencesGroup *grp, const char *title, const char *key, double def) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    GtkWidget *spin = gtk_spin_button_new_with_range(0.1, 5.0, 0.1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(spin), 2);
    gtk_widget_set_valign(spin, GTK_ALIGN_CENTER);
    const char *v = config_get(&cfg, key);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), v ? atof(v) : def);
    g_signal_connect(spin, "value-changed", G_CALLBACK(on_float_spin), (gpointer)key);
    adw_action_row_add_suffix(row, spin);
    adw_preferences_group_add(grp, GTK_WIDGET(row));
    return GTK_SPIN_BUTTON(spin);
}

/* ── Build UI ── */
static void on_activate(GtkApplication *app, gpointer u) {
    (void)u;
    config_read(get_config_path(), &cfg);
    initializing = TRUE;

    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "Fenboard");
    gtk_window_set_default_size(GTK_WINDOW(win), 460, 700);

    toast_overlay = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), GTK_WIDGET(toast_overlay));

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    adw_toast_overlay_set_child(toast_overlay, box);
    gtk_box_append(GTK_BOX(box), adw_header_bar_new());

    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());

    /* ── General ── */
    AdwPreferencesGroup *gen = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(gen, "General");
    adw_preferences_page_add(page, gen);

    /* Master switch */
    GtkWidget *msw = gtk_switch_new();
    gtk_widget_set_valign(msw, GTK_ALIGN_CENTER);
    char sr[64]; send_command("status", sr, sizeof(sr));
    gtk_switch_set_active(GTK_SWITCH(msw), strstr(sr,"running")!=NULL);
    g_signal_connect(msw, "notify::active", G_CALLBACK(on_master_toggle), NULL);
    AdwActionRow *mr = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mr), "Overlay Active");
    adw_action_row_add_suffix(mr, msw);
    adw_preferences_group_add(gen, GTK_WIDGET(mr));

    /* KB switch */
    const char *kv = config_get(&cfg, "keyboard");
    GtkWidget *ksw = gtk_switch_new();
    gtk_widget_set_valign(ksw, GTK_ALIGN_CENTER);
    gtk_switch_set_active(GTK_SWITCH(ksw), !kv || strcmp(kv,"on")==0);
    g_signal_connect(ksw, "notify::active", G_CALLBACK(on_kb_toggle), NULL);
    AdwActionRow *kr = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(kr), "Keyboard");
    adw_action_row_add_suffix(kr, ksw);
    adw_preferences_group_add(gen, GTK_WIDGET(kr));

    /* Mouse switch */
    const char *mval = config_get(&cfg, "mouse");
    GtkWidget *msw2 = gtk_switch_new();
    gtk_widget_set_valign(msw2, GTK_ALIGN_CENTER);
    gtk_switch_set_active(GTK_SWITCH(msw2), !mval || strcmp(mval,"on")==0);
    g_signal_connect(msw2, "notify::active", G_CALLBACK(on_mouse_toggle), NULL);
    AdwActionRow *mmr = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mmr), "Mouse");
    adw_action_row_add_suffix(mmr, msw2);
    adw_preferences_group_add(gen, GTK_WIDGET(mmr));

    /* Controller: off / auto (only while a gamepad is connected) / on */
    GtkStringList *csl = gtk_string_list_new((const char*const[]){"Off","Auto (when connected)","Always",NULL});
    AdwComboRow *ccr = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ccr), "Controller");
    adw_combo_row_set_model(ccr, G_LIST_MODEL(csl));
    const char *cv = config_get(&cfg, "controller");
    guint cidx = 1;
    for (guint i = 0; cv && i < 3; i++) if (strcmp(cv, controller_modes[i]) == 0) cidx = i;
    adw_combo_row_set_selected(ccr, cidx);
    g_signal_connect(ccr, "notify::selected", G_CALLBACK(on_controller_changed), NULL);
    adw_preferences_group_add(gen, GTK_WIDGET(ccr));

    add_float_spin_row(gen, "Keyboard Scale", "scale", 1.3);
    add_float_spin_row(gen, "Mouse Scale", "mouse_scale", 1.3);
    add_float_spin_row(gen, "Controller Scale", "controller_scale", 1.3);

    /* ── Match Timer ── */
    AdwPreferencesGroup *tim = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(tim, "Match Timer");
    adw_preferences_page_add(page, tim);
    adw_preferences_group_set_description(tim,
        "F1/F2 select player · mouse thumb button starts/pauses · Super+A/S resets P1/P2");
    const char *tv = config_get(&cfg, "timer_enabled");
    GtkWidget *tsw = gtk_switch_new();
    gtk_widget_set_valign(tsw, GTK_ALIGN_CENTER);
    gtk_switch_set_active(GTK_SWITCH(tsw), !tv || strcmp(tv, "on") == 0 || strcmp(tv, "true") == 0);
    g_signal_connect(tsw, "notify::active", G_CALLBACK(on_timer_toggle), NULL);
    AdwActionRow *tr = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(tr), "Show Timer");
    adw_action_row_add_suffix(tr, tsw);
    adw_preferences_group_add(tim, GTK_WIDGET(tr));
    add_float_spin_row(tim, "Timer Scale", "timer_scale", 1.0);
    add_spin_row(tim, "Horizontal Offset", "timer_offset_x", 0);
    add_spin_row(tim, "Top Margin", "timer_offset_y", 18);

    /* ── Position ── */
    AdwPreferencesGroup *pos = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(pos, "Screen Position");
    adw_preferences_page_add(page, pos);

    GtkStringList *psl = gtk_string_list_new(NULL);
    for(int i=0;i<NUM_PRESETS;i++) gtk_string_list_append(psl, presets[i].label);
    AdwComboRow *pcr = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(pcr), "Position");
    adw_combo_row_set_model(pcr, G_LIST_MODEL(psl));
    const char *anch = config_get(&cfg, "anchor");
    int pidx = 2;
    if (anch) for(int i=0;i<NUM_PRESETS;i++) if(strcmp(anch,presets[i].anchor)==0){pidx=i;break;}
    adw_combo_row_set_selected(pcr, pidx);
    g_signal_connect(pcr, "notify::selected", G_CALLBACK(on_position_changed), NULL);
    adw_preferences_group_add(pos, GTK_WIDGET(pcr));

    /* ── Layout Mode ── */
    AdwPreferencesGroup *lay = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(lay, "Layout Mode");
    adw_preferences_page_add(page, lay);

    GtkStringList *msl = gtk_string_list_new((const char*const[]){"Auto","Manual (Drag)",NULL});
    AdwComboRow *mcr = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mcr), "Mode");
    adw_combo_row_set_model(mcr, G_LIST_MODEL(msl));
    const char *lm = config_get(&cfg, "layout_mode");
    gboolean is_manual = (lm && strcmp(lm,"manual")==0);
    adw_combo_row_set_selected(mcr, is_manual ? 1 : 0);
    g_signal_connect(mcr, "notify::selected", G_CALLBACK(on_mode_changed), NULL);
    adw_preferences_group_add(lay, GTK_WIDGET(mcr));

    /* Auto-only: swap button */
    auto_group_w = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(auto_group_w), "Swap Keyboard and Mouse");
    GtkWidget *sbtn = gtk_button_new_with_label("Swap");
    gtk_widget_set_valign(sbtn, GTK_ALIGN_CENTER);
    g_signal_connect(sbtn, "clicked", G_CALLBACK(on_swap), NULL);
    adw_action_row_add_suffix(ADW_ACTION_ROW(auto_group_w), sbtn);
    adw_preferences_group_add(lay, auto_group_w);
    gtk_widget_set_visible(auto_group_w, !is_manual);

    /* ── Manual Mode Group ── */
    AdwPreferencesGroup *man = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(man, "Manual Layout");
    adw_preferences_group_set_description(man, "Drag blocks to reposition, or use spinners for precision");
    adw_preferences_page_add(page, man);
    manual_group_w = GTK_WIDGET(man);
    gtk_widget_set_visible(manual_group_w, is_manual);

    /* Calculate monitor scale for mini-map */
    GdkDisplay *disp = gdk_display_get_default();
    GListModel *mons = gdk_display_get_monitors(disp);
    if (g_list_model_get_n_items(mons) > 0) {
        GdkMonitor *mon = g_list_model_get_item(mons, 0);
        GdkRectangle geom;
        gdk_monitor_get_geometry(mon, &geom);
        ds.monitor_w = geom.width;
        ds.monitor_h = geom.height;
    } else {
        ds.monitor_w = 1920;
        ds.monitor_h = 1080;
    }
    ds.scale = 400.0 / ds.monitor_w;

    /* Drag area mini-map */
    drag_area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(drag_area), (int)(ds.monitor_w * ds.scale));
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(drag_area), (int)(ds.monitor_h * ds.scale));
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(drag_area), draw_preview, NULL, NULL);

    /* Init drag state from config */
    const char *v;
    v = config_get(&cfg,"keyboard_offset_x"); ds.kb_x = v ? fmax(0,atof(v)) : 100;
    v = config_get(&cfg,"keyboard_offset_y"); ds.kb_y = v ? fmax(0,atof(v)) : 100;
    v = config_get(&cfg,"mouse_offset_x");    ds.mx   = v ? fmax(0,atof(v)) : 400;
    v = config_get(&cfg,"mouse_offset_y");    ds.my   = v ? fmax(0,atof(v)) : 100;
    ds.target = 0;

    GtkGesture *gesture = gtk_gesture_drag_new();
    g_signal_connect(gesture, "drag-begin", G_CALLBACK(on_drag_begin), NULL);
    g_signal_connect(gesture, "drag-update", G_CALLBACK(on_drag_update), NULL);
    g_signal_connect(gesture, "drag-end", G_CALLBACK(on_drag_end), NULL);
    gtk_widget_add_controller(drag_area, GTK_EVENT_CONTROLLER(gesture));

    /* Wrap drag mini-map in a frame directly (no scrolling needed since it's scaled) */
    GtkWidget *frame = gtk_frame_new(NULL);
    gtk_widget_set_halign(frame, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(frame, 12);
    gtk_widget_set_margin_bottom(frame, 12);
    gtk_frame_set_child(GTK_FRAME(frame), drag_area);
    adw_preferences_group_add(man, frame);

    /* Offset spinners */
    sp_kx = add_spin_row(man, "Keyboard X", "keyboard_offset_x", ds.kb_x);
    sp_ky = add_spin_row(man, "Keyboard Y", "keyboard_offset_y", ds.kb_y);
    sp_mx = add_spin_row(man, "Mouse X",    "mouse_offset_x",    ds.mx);
    sp_my = add_spin_row(man, "Mouse Y",    "mouse_offset_y",    ds.my);
    add_spin_row(man, "Controller X", "controller_offset_x", 0);
    add_spin_row(man, "Controller Y", "controller_offset_y", 260);

    /* ── Colors ── */
    AdwPreferencesGroup *col = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(col, "Colors");
    adw_preferences_page_add(page, col);
    add_color_row(col, "Active Color",  "color_active",  "fde047dd");
    add_color_row(col, "Outline Color", "color_outline", "99999999");
    add_color_row(col, "Text Color",    "color_text",    "ffffffff");

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(page));
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);

    initializing = FALSE;
    gtk_window_present(GTK_WINDOW(win));
}

int run_gui(int argc, char **argv) {
    AdwApplication *app = adw_application_new("org.eulfen.fenboard", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    int s = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return s;
}
