#ifndef POWERCAP_WINDOW_H
#define POWERCAP_WINDOW_H

#include <adwaita.h>

G_BEGIN_DECLS

#define POWERCAP_TYPE_WINDOW (powercap_window_get_type())
G_DECLARE_FINAL_TYPE(PowercapWindow, powercap_window, POWERCAP, WINDOW, AdwApplicationWindow)

PowercapWindow *powercap_window_new(AdwApplication *app);
void powercap_window_set_readonly(PowercapWindow *self, gboolean readonly_mode);
void powercap_window_show_toast(PowercapWindow *self, const char *message);
void powercap_window_telemetry_finished(PowercapWindow *self);

G_END_DECLS

#endif
