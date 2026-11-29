#define _GNU_SOURCE

#include <adwaita.h>
#include <gdk/gdk.h>
#include <gdk/wayland/gdkwayland.h>
#include <gdk/x11/gdkx.h>
#include <gtk/gtk.h>
#include <glib.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

#define UI_CHECK(cond)                                                     \
    do {                                                                   \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);\
        }                                                                  \
    } while (0)

static gboolean quit_cb(gpointer app)
{
    g_application_quit(G_APPLICATION(app));
    return G_SOURCE_REMOVE;
}

static void on_activate(GApplication *app, gpointer user_data)
{
    (void)user_data;
    GtkWindow *win = GTK_WINDOW(adw_application_window_new(GTK_APPLICATION(app)));
    gtk_window_set_title(win, "ui-test");

    AdwToastOverlay *overlay = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    adw_toast_overlay_set_child(overlay, box);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), GTK_WIDGET(overlay));

    GtkButton *btn = GTK_BUTTON(gtk_button_new_with_label("25"));
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(btn));
    adw_toast_overlay_add_toast(overlay, adw_toast_new("preset-applied"));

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

    g_timeout_add(300, quit_cb, app);
    gtk_window_present(win);
}

int main(int argc, char **argv)
{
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
