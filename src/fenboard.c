#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>
#include <unistd.h>
#include <stdbool.h>
#include "config_parser.h"

#ifdef HAVE_GUI
extern int run_gui(int argc, char **argv);
#endif

char *get_config_path(void) { return inputvis_config_path(); }

static bool is_running() {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, inputvis_sock_path(), sizeof(addr.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
        char buf[256];
        send(fd, "status\n", 7, 0);
        int n = recv(fd, buf, sizeof(buf) - 1, 0);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            return strstr(buf, "running") != NULL;
        }
    }
    close(fd);
    return false;
}

void send_command(const char *cmd, char *out_resp, size_t max_len) {
    if (out_resp) out_resp[0] = '\0';
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, inputvis_sock_path(), sizeof(addr.sun_path) - 1);
    
    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
    
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
        char buf[256];
        snprintf(buf, sizeof(buf), "%s\n", cmd);
        send(fd, buf, strlen(buf), 0);
        if (out_resp && max_len > 0) {
            int n = recv(fd, out_resp, max_len - 1, 0);
            if (n > 0) {
                out_resp[n] = '\0';
                char *newline = strchr(out_resp, '\n');
                if (newline) *newline = '\0';
            }
        }
    }
    close(fd);
}

static void print_usage() {
    printf("Usage: fenboard <command> [args]\n\n"
           "Commands:\n"
           "  start                  Start the overlay\n"
           "  stop                   Stop the overlay\n"
           "  toggle                 Toggle overlay on/off\n"
           "  status                 Print running state and config summary\n"
           "  set <key> <value>      Set config value\n"
           "  swap                   Swap keyboard/mouse positions\n"
           "  reload                 Force config reload\n"
           "  match <cmd> [1|2]      Match timer: toggle|start|pause|switch|reset|winner|status\n"
           "                         (no player number = the active player; reset alone = both)\n"
           "  config                 Print config file path\n"
           "  gui                    Launch the graphical configurator\n");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 0;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "gui") == 0) {
#ifdef HAVE_GUI
        // Strip the first argument so GTK doesn't try to open "gui" as a file
        char *gui_argv[2] = { argv[0], NULL };
        return run_gui(1, gui_argv);
#else
        fprintf(stderr, "fenboard was built without the GUI (gtk4/libadwaita not found at build time).\n");
        return 1;
#endif
    } else if (strcmp(cmd, "start") == 0) {
        if (is_running()) {
            printf("Overlay is already running.\n");
        } else {
            if (system("inputvis &") == 0) {
                printf("Overlay started.\n");
            } else {
                fprintf(stderr, "Failed to start overlay. Is 'inputvis' in PATH?\n");
                return 1;
            }
        }
    } else if (strcmp(cmd, "stop") == 0) {
        if (!is_running()) {
            printf("Overlay is not running.\n");
        } else {
            send_command("stop", NULL, 0);
            printf("Overlay stopped.\n");
        }
    } else if (strcmp(cmd, "toggle") == 0) {
        if (is_running()) {
            send_command("stop", NULL, 0);
            printf("Overlay stopped.\n");
        } else {
            if (system("inputvis &") == 0) printf("Overlay started.\n");
        }
    } else if (strcmp(cmd, "status") == 0) {
        printf("Overlay: %s\n", is_running() ? "running" : "stopped");
        struct fenboard_config cfg;
        config_read(get_config_path(), &cfg);
        const char *keys[] = {"anchor", "layout_mode", "color_active", "color_outline", "color_text",
                              "keyboard", "mouse", "layout_swap",
                              "keyboard_offset_x", "keyboard_offset_y",
                              "mouse_offset_x", "mouse_offset_y",
                              "controller", "controller_scale",
                              "controller_offset_x", "controller_offset_y", "controller_swap_xy",
                              "timer_enabled", "timer_offset_x", "timer_offset_y",
                              "timer_scale", "timer_font_size"};
        for (size_t i = 0; i < sizeof(keys)/sizeof(keys[0]); i++) {
            const char *val = config_get(&cfg, keys[i]);
            if (val) printf("  %s = %s\n", keys[i], val);
        }
    } else if (strcmp(cmd, "swap") == 0) {
        char resp[256];
        send_command("swap", resp, sizeof(resp));
        if (resp[0]) printf("Swap: %s\n", resp);
        else fprintf(stderr, "Overlay is not running.\n");
    } else if (strcmp(cmd, "reload") == 0) {
        char resp[256];
        send_command("reload", resp, sizeof(resp));
        if (resp[0]) printf("Reload: %s\n", resp);
        else fprintf(stderr, "Overlay is not running.\n");
    } else if (strcmp(cmd, "match") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: fenboard match <toggle|start|pause|switch|reset|winner|status> [1|2]\n");
            return 1;
        }
        char mcmd[64], resp[256];
        snprintf(mcmd, sizeof(mcmd), "match %s%s%s", argv[2], argc > 3 ? " " : "", argc > 3 ? argv[3] : "");
        send_command(mcmd, resp, sizeof(resp));
        if (!resp[0]) { fprintf(stderr, "Overlay is not running.\n"); return 1; }
        printf("%s\n", resp);
        if (strncmp(resp, "error", 5) == 0) return 1;
    } else if (strcmp(cmd, "config") == 0) {
        printf("%s\n", get_config_path());
    } else if (strcmp(cmd, "set") == 0) {
        if (argc < 4) {
            fprintf(stderr, "Usage: fenboard set <key> <value>\n");
            return 1;
        }
        const char *key = argv[2];
        const char *val = argv[3];
        
        struct fenboard_config cfg;
        config_read(get_config_path(), &cfg);
        
        if (strcmp(key, "position") == 0) {
            const char *anchor = "bottom-right";
            int mt = 0, mr = 0, mb = 0, ml = 0;
            if (strcmp(val, "bottom-left") == 0) { anchor = "bottom-left"; ml = 18; mb = 220; }
            else if (strcmp(val, "bottom-right") == 0) { anchor = "bottom-right"; mr = 18; mb = 220; }
            else if (strcmp(val, "top-left") == 0) { anchor = "top-left"; ml = 18; mt = 18; }
            else if (strcmp(val, "top-right") == 0) { anchor = "top-right"; mr = 18; mt = 18; }
            else if (strcmp(val, "center-left-upper") == 0) { anchor = "bottom-left"; ml = 18; mb = 550; }
            else if (strcmp(val, "center-left-lower") == 0) { anchor = "bottom-left"; ml = 18; mb = 218; }
            else if (strcmp(val, "center-right-upper") == 0) { anchor = "bottom-right"; mr = 18; mb = 550; }
            else if (strcmp(val, "center-right-lower") == 0) { anchor = "bottom-right"; mr = 18; mb = 218; }
            else if (strcmp(val, "center-left") == 0 || strcmp(val, "left") == 0) { anchor = "left"; ml = 18; }
            else if (strcmp(val, "center-right") == 0 || strcmp(val, "right") == 0) { anchor = "right"; mr = 18; }
            
            config_set(&cfg, "anchor", anchor);
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", mt); config_set(&cfg, "margin_top", buf);
            snprintf(buf, sizeof(buf), "%d", mr); config_set(&cfg, "margin_right", buf);
            snprintf(buf, sizeof(buf), "%d", mb); config_set(&cfg, "margin_bottom", buf);
            snprintf(buf, sizeof(buf), "%d", ml); config_set(&cfg, "margin_left", buf);
        } else {
            if (strcmp(key, "color-active") == 0) key = "color_active";
            if (strcmp(key, "color-outline") == 0) key = "color_outline";
            if (strcmp(key, "color-text") == 0) key = "color_text";
            config_set(&cfg, key, val);
        }
        
        config_write(get_config_path(), &cfg);
        
        char resp[256];
        send_command("reload", resp, sizeof(resp));
        if (resp[0]) printf("Set %s = %s (overlay: %s)\n", key, val, resp);
        else printf("Set %s = %s (overlay not running)\n", key, val);
        
    } else {
        fprintf(stderr, "Unknown command: %s\n", cmd);
        print_usage();
        return 1;
    }

    return 0;
}
