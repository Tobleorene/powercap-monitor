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

static int run_poll(const pc_paths *p, PowercapWindow *win)
{
    poll_done = 0;
    poll_have_power = 0;
    poll_w = -1.0;
    powercap_telemetry_async(p, win, NULL, poll_cb);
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

    /* Regression (QA2-07): the GUI must not read RAPL energy counters itself
     * (least privilege — power arrives via powercapd's GetStatus PowerWatts).
     * Two polls must complete cleanly and never report local power. */
    pc_paths p;
    pc_paths_init(&p);
    wr_file("class/powercap/intel-rapl:0/energy_uj", "1000000\n");
    UI_CHECK(run_poll(&p, win) == 1);
    UI_CHECK(poll_have_power == 0);
    g_usleep(350000);
    wr_file("class/powercap/intel-rapl:0/energy_uj", "4400000\n");
    UI_CHECK(run_poll(&p, win) == 1);
    UI_CHECK(poll_have_power == 0);
    printf("ui-telemetry: polls clean, no local RAPL power read\n");

    /* Q3-05/Q3-02: the GUI consumes the daemon's GetStatus payload. Power is
     * displayed ONLY when PowerValid is true; invalid/unavailable must show
     * the em-dash, never "0.0 W" or a stale value. */
    {
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "Mode", g_variant_new_string("full"));
        g_variant_builder_add(&b, "{sv}", "Verify", g_variant_new_string("applied"));
        g_variant_builder_add(&b, "{sv}", "PowerValid", g_variant_new_boolean(FALSE));
        g_variant_builder_add(&b, "{sv}", "PowerWatts", g_variant_new_double(0.0));
        GVariant *st = g_variant_new("(a{sv})", &b);
        powercap_window_apply_status_variant(win, st);
        g_variant_unref(st);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "—") == 0);
    }
    {
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "Mode", g_variant_new_string("full"));
        g_variant_builder_add(&b, "{sv}", "Verify", g_variant_new_string("applied"));
        g_variant_builder_add(&b, "{sv}", "PowerValid", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&b, "{sv}", "PowerWatts", g_variant_new_double(12.5));
        GVariant *st = g_variant_new("(a{sv})", &b);
        powercap_window_apply_status_variant(win, st);
        g_variant_unref(st);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "12.5 W") == 0);
    }
    {
        /* stale protection: a later invalid status must clear the old value */
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "Mode", g_variant_new_string("full"));
        g_variant_builder_add(&b, "{sv}", "Verify", g_variant_new_string("unavailable"));
        g_variant_builder_add(&b, "{sv}", "PowerValid", g_variant_new_boolean(FALSE));
        g_variant_builder_add(&b, "{sv}", "PowerWatts", g_variant_new_double(99.0));
        GVariant *st = g_variant_new("(a{sv})", &b);
        powercap_window_apply_status_variant(win, st);
        g_variant_unref(st);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "—") == 0);
        printf("ui-status: PowerValid=false shows em-dash, valid shows value, stale cleared\n");
    }
    {
        /* R4-06/U5: a local telemetry callback must NOT overwrite the daemon's
         * valid CPU power value (single producer: daemon status) */
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "Mode", g_variant_new_string("full"));
        g_variant_builder_add(&b, "{sv}", "PowerValid", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&b, "{sv}", "PowerWatts", g_variant_new_double(12.5));
        GVariant *st = g_variant_new("(a{sv})", &b);
        powercap_window_apply_status_variant(win, st);
        g_variant_unref(st);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "12.5 W") == 0);
        PowercapTelemetry t = {0};
        powercap_window_on_telemetry(win, &t);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "12.5 W") == 0);
        /* and the reverse order: telemetry first, then valid status */
        powercap_window_on_telemetry(win, &t);
        GVariantBuilder b2;
        g_variant_builder_init(&b2, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b2, "{sv}", "PowerValid", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&b2, "{sv}", "PowerWatts", g_variant_new_double(12.5));
        GVariant *st2 = g_variant_new("(a{sv})", &b2);
        powercap_window_apply_status_variant(win, st2);
        g_variant_unref(st2);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "12.5 W") == 0);
        /* U6: PowerWatts without PowerValid must not invent "0.0 W" */
        GVariantBuilder b3;
        g_variant_builder_init(&b3, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b3, "{sv}", "PowerWatts", g_variant_new_double(0.0));
        GVariant *st3 = g_variant_new("(a{sv})", &b3);
        powercap_window_apply_status_variant(win, st3);
        g_variant_unref(st3);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "—") == 0);
        /* U7: a payload with no power fields must clear to em-dash, not keep stale */
        GVariantBuilder b4;
        g_variant_builder_init(&b4, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b4, "{sv}", "PowerValid", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&b4, "{sv}", "PowerWatts", g_variant_new_double(12.5));
        GVariant *st4 = g_variant_new("(a{sv})", &b4);
        powercap_window_apply_status_variant(win, st4);
        g_variant_unref(st4);
        GVariantBuilder b5;
        g_variant_builder_init(&b5, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b5, "{sv}", "Mode", g_variant_new_string("full"));
        GVariant *st5 = g_variant_new("(a{sv})", &b5);
        powercap_window_apply_status_variant(win, st5);
        g_variant_unref(st5);
        UI_CHECK(strcmp(powercap_window_cpu_power_text(win), "—") == 0);
        printf("ui-status: both callback orders keep daemon power; missing fields show em-dash\n");
    }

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
