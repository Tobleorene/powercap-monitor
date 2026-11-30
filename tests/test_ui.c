#define _GNU_SOURCE

#include "window.h"
#include "telemetry.h"
#include "pc_core.h"

#include <adwaita.h>
#include <gdk/gdk.h>
#include <gdk/wayland/gdkwayland.h>
#include <gdk/x11/gdkx.h>
#include <gtk/gtk.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;

#define UI_CHECK(cond)                                                     \
    do {                                                                   \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);\
        }                                                                  \
    } while (0)

static char g_root[PC_PATH_MAX];

static void wr_file(const char *rel, const char *text)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), g_root, rel) != 0) {
        return;
    }
    char dir[PC_PATH_MAX];
    pc_copy(dir, sizeof(dir), path);
    char *slash = strrchr(dir, '/');
    if (slash != NULL) {
        *slash = '\0';
        char tmp[PC_PATH_MAX];
        pc_copy(tmp, sizeof(tmp), dir);
        for (char *q = tmp + 1; *q != '\0'; q++) {
            if (*q == '/') {
                *q = '\0';
                mkdir(tmp, 0755);
                *q = '/';
            }
        }
        mkdir(tmp, 0755);
    }
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static volatile int poll_done;
static int poll_have_power;
static double poll_w;

static void poll_cb(struct _PowercapWindow *win, const PowercapTelemetry *t)
{
    (void)win;
    poll_have_power = t->have_power;
    poll_w = t->cpu_power_w;
    poll_done = 1;
}

static int run_poll(const pc_paths *p, PowercapWindow *win, PowercapEnergySample *es)
{
    poll_done = 0;
    poll_have_power = 0;
    poll_w = -1.0;
    powercap_telemetry_async(p, win, NULL, es, poll_cb);
    for (int i = 0; i < 300 && !poll_done; i++) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(10000);
    }
    return poll_done;
}

static gboolean quit_cb(gpointer app)
{
    g_application_quit(G_APPLICATION(app));
    return G_SOURCE_REMOVE;
}

static void on_activate(GApplication *app, gpointer user_data)
{
    (void)user_data;
    /* instantiate the real application window: any construction-time
     * Gtk/Adw CRITICAL aborts under G_DEBUG=fatal-criticals */
    PowercapWindow *win = powercap_window_new(ADW_APPLICATION(app));
    gtk_window_set_title(GTK_WINDOW(win), "ui-test");
    powercap_window_show_toast(win, "ui-test-toast");

    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(win));
    if (display != NULL && GDK_IS_WAYLAND_DISPLAY(display)) {
        printf("ui-backend: Wayland (Native)\n");
    } else if (display != NULL && GDK_IS_X11_DISPLAY(display)) {
        printf("ui-backend: X11\n");
    } else {
        printf("ui-backend: other\n");
    }

    UI_CHECK(GTK_IS_APPLICATION(app));
    UI_CHECK(adw_application_window_get_content(ADW_APPLICATION_WINDOW(win)) != NULL);
    UI_CHECK(gtk_widget_get_display(GTK_WIDGET(win)) != NULL);

    gtk_window_present(GTK_WINDOW(win));

    /* Regression: two consecutive telemetry polls over an advancing
     * energy_uj must prime on poll 1 and report positive power on poll 2.
     * (Ephemeral per-task state used to reset 'primed' every tick, so the
     * CPU package power row never left its em-dash placeholder.) */
    pc_paths p;
    pc_paths_init(&p);
    PowercapEnergySample es;
    memset(&es, 0, sizeof(es));
    wr_file("class/powercap/intel-rapl:0/energy_uj", "1000000\n");
    UI_CHECK(run_poll(&p, win, &es) == 1);
    UI_CHECK(es.primed == TRUE);
    UI_CHECK(poll_have_power == 0);
    g_usleep(350000);
    wr_file("class/powercap/intel-rapl:0/energy_uj", "4400000\n");
    UI_CHECK(run_poll(&p, win, &es) == 1);
    UI_CHECK(poll_have_power == 1);
    UI_CHECK(poll_w > 0.0 && poll_w < 1000.0);
    printf("ui-telemetry: poll2 power=%.2f W\n", poll_w);

    g_timeout_add(2500, quit_cb, app);
}

int main(int argc, char **argv)
{
    char tmpl[] = "/tmp/powercap-uitestXXXXXX";
    if (mkdtemp(tmpl) == NULL) {
        fprintf(stderr, "ui-test: mkdtemp failed\n");
        return 1;
    }
    pc_copy(g_root, sizeof(g_root), tmpl);
    char state[PC_PATH_MAX];
    if (pc_join(state, sizeof(state), g_root, "state") != 0) {
        return 1;
    }
    mkdir(state, 0755);
    setenv("POWERCAP_SYSFS_ROOT", g_root, 1);
    setenv("POWERCAP_STATE_DIR", state, 1);

    wr_file("class/powercap/intel-rapl:0/name", "package-0\n");
    wr_file("class/powercap/intel-rapl:0/max_energy_range_uj", "262143328850\n");
    wr_file("class/powercap/intel-rapl:0/constraint_0_name", "long_term\n");
    wr_file("class/powercap/intel-rapl:0/constraint_0_power_limit_uw", "25000000\n");
    wr_file("class/powercap/intel-rapl:0/constraint_1_name", "short_term\n");
    wr_file("class/powercap/intel-rapl:0/constraint_1_power_limit_uw", "25000000\n");
    wr_file("class/powercap/intel-rapl:0/constraint_2_name", "peak_power\n");
    wr_file("class/powercap/intel-rapl:0/constraint_2_power_limit_uw", "150000000\n");

    if (!gtk_init_check()) {
        printf("ui-test: SKIP (no display)\n");
        return 77;
    }
    AdwApplication *app = adw_application_new("io.github.powercap.Monitor.Test",
                                             G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    if (failures != 0) {
        fprintf(stderr, "ui-test: %d failures\n", failures);
        return 1;
    }
    printf("ui-test: OK\n");
    return status == 0 ? 0 : 1;
}
