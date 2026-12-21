#define _GNU_SOURCE

#include <adwaita.h>
#include <glib.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>

#include "window.h"
#include "selftest.h"

#define PC_APP_ID "io.github.powercap.Monitor"

#ifndef PC_VERSION_STRING
#define PC_VERSION_STRING "0.0.0"
#endif

static const char kAppCss[] =
    ".pc-badge { font-weight: 700; }";

static void load_css(void)
{
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, kAppCss);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                               GTK_STYLE_PROVIDER(provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

static void on_activate(GApplication *app, gpointer user_data)
{
    (void)user_data;
    load_css();
    PowercapWindow *win = powercap_window_new(ADW_APPLICATION(app));
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--self-test") == 0) {
        return powercap_self_test();
    }
    if (argc > 1 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0)) {
        printf("powercap-gui %s\n", PC_VERSION_STRING);
        return 0;
    }

    AdwApplication *app = adw_application_new(PC_APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
