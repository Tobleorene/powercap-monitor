#define _GNU_SOURCE

#include "selftest.h"

#include "pc_core.h"

#include <gio/gio.h>
#include <gdk/gdk.h>
#include <gdk/wayland/gdkwaylanddisplay.h>
#include <gdk/x11/gdkx11display.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *detect_display_backend(void)
{
    static char buf[160];
    GdkDisplay *display = gdk_display_get_default();
    const char *env_wayland = getenv("WAYLAND_DISPLAY");
    const char *env_x11 = getenv("DISPLAY");

    if (display != NULL && GDK_IS_WAYLAND_DISPLAY(display)) {
        snprintf(buf, sizeof(buf), "Wayland (Native)");
        return buf;
    }
    if (display != NULL && GDK_IS_X11_DISPLAY(display)) {
        if (env_wayland != NULL && env_wayland[0] != '\0') {
            snprintf(buf, sizeof(buf),
                     "X11/XWayland (WARNING: WAYLAND_DISPLAY is set but GDK fell back to X11)");
        } else {
            snprintf(buf, sizeof(buf), "X11 (native session)");
        }
        return buf;
    }
    if (env_wayland != NULL && env_wayland[0] != '\0') {
        snprintf(buf, sizeof(buf), "Wayland expected (WAYLAND_DISPLAY=%s), no GDK display yet",
                 env_wayland);
        return buf;
    }
    if (env_x11 != NULL && env_x11[0] != '\0') {
        snprintf(buf, sizeof(buf), "X11 expected (DISPLAY set), no GDK display yet");
        return buf;
    }
    snprintf(buf, sizeof(buf), "unknown (no display)");
    return buf;
}

static int check_daemon_dbus(gboolean *present, gboolean *has_powercap)
{
    *present = FALSE;
    *has_powercap = FALSE;
    GError *error = NULL;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    if (bus == NULL) {
        if (error != NULL) {
            fprintf(stderr, "self-test: system bus unavailable: %s\n", error->message);
            g_error_free(error);
        }
        return -1;
    }
    *present = TRUE;
    GVariant *ret = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "ListNames", NULL, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (ret != NULL) {
        GVariantIter *iter = NULL;
        g_variant_get(ret, "(as)", &iter);
        gchar *name = NULL;
        while (g_variant_iter_next(iter, "&s", &name)) {
            if (strcmp(name, "io.github.powercap.Daemon") == 0) {
                *has_powercap = TRUE;
            }
        }
        g_variant_iter_free(iter);
        g_variant_unref(ret);
    } else if (error != NULL) {
        g_error_free(error);
    }
    g_object_unref(bus);
    return 0;
}

int powercap_self_test(void)
{
    gtk_init();

    pc_paths p;
    pc_paths_init(&p);

    gboolean bus_present = FALSE;
    gboolean daemon_present = FALSE;
    check_daemon_dbus(&bus_present, &daemon_present);

    char *core_report = pc_diag_report(&p, detect_display_backend());

    printf("# powercap-gui --self-test\n\n");
    printf("- Display Backend: %s\n", detect_display_backend());
    printf("- Application ID: io.github.powercap.Monitor\n");
    printf("- Desktop entry: io.github.powercap.Monitor.desktop (StartupWMClass matches)\n");
    printf("- System D-Bus: %s\n", bus_present ? "reachable" : "unavailable");
    printf("- powercapd on system bus: %s\n", daemon_present ? "yes" : "no");
    printf("- Polkit policy installed: %s\n",
           pc_path_exists("/usr/share/polkit-1/actions/io.github.powercap.Daemon.policy")
               ? "yes"
               : "no (not installed)");
    printf("- D-Bus policy installed: %s\n",
           pc_path_exists("/usr/share/dbus-1/system.d/io.github.powercap.Daemon.conf")
               ? "yes"
               : "no (not installed)");
    if (core_report != NULL) {
        printf("\n%s", core_report);
        free(core_report);
    }
    return 0;
}
