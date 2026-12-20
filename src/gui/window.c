#define _GNU_SOURCE

#include "window.h"
#include "telemetry.h"

#include "pc_core.h"

#include <gio/gio.h>
#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define PC_DBUS_NAME "io.github.powercap.Daemon"
#define PC_DBUS_PATH "/io/github/powercap/Daemon"
#define PC_DBUS_IFACE "io.github.powercap.Daemon"

typedef struct {
    GWeakRef weak;
} WeakPayload;

static void refresh_status(PowercapWindow *self);
#define PC_TELEMETRY_INTERVAL_MS 1500

struct _PowercapWindow {
    AdwApplicationWindow parent;

    AdwBanner *banner;
    AdwToastOverlay *toasts;
    GtkScale *cap_scale;
    GtkLabel *cap_value;
    GtkBox *preset_box;
    GtkButton *apply_button;
    AdwActionRow *row_cpu_temp;
    AdwActionRow *row_nvme_temp;
    AdwActionRow *row_cpu_freq;
    AdwActionRow *row_cpu_power;
    AdwActionRow *row_fan;
    AdwActionRow *row_gpu;
    AdwActionRow *row_limit;
    AdwActionRow *row_mode;
    GtkLabel *badge_cpu_temp;
    GtkLabel *badge_power;
    GtkLabel *badge_gpu;

    pc_paths paths;
    double min_watts;
    double max_watts;
    double pending_watts;
    guint telemetry_source;
    gboolean telemetry_in_flight;
    GCancellable *cancellable;
    GDBusConnection *bus;
};

G_DEFINE_FINAL_TYPE(PowercapWindow, powercap_window, ADW_TYPE_APPLICATION_WINDOW)

static const char *const kPresetWatts[] = {"25", "35", "45", "65", "Stock", NULL};

static void set_row_value(AdwActionRow *row, GtkLabel *badge, const char *text)
{
    if (row != NULL) {
        adw_action_row_set_subtitle(row, text);
    }
    if (badge != NULL) {
        gtk_label_set_text(badge, text);
    }
}

static void on_call_ready(GObject *source, GAsyncResult *res, gpointer user_data)
{
    WeakPayload *payload = user_data;
    PowercapWindow *self = g_weak_ref_get(&payload->weak);
    GError *error = NULL;
    GVariant *ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);
    if (self != NULL) {
        if (ret == NULL) {
            char msg[192];
            snprintf(msg, sizeof(msg), "powercapd rejected the request: %s",
                     error != NULL && error->message != NULL ? error->message : "unknown error");
            powercap_window_show_toast(self, msg);
            refresh_status(self);
        } else {
            powercap_window_show_toast(self, "Applied");
            refresh_status(self);
        }
    }
    if (ret != NULL) {
        g_variant_unref(ret);
    }
    if (error != NULL) {
        g_error_free(error);
    }
    if (self != NULL) {
        g_object_unref(self);
    }
    g_weak_ref_clear(&payload->weak);
    g_free(payload);
}

static void on_apply_clicked(GtkButton *button, gpointer user_data)
{
    PowercapWindow *self = POWERCAP_WINDOW(user_data);
    (void)button;
    double watts = gtk_range_get_value(GTK_RANGE(self->cap_scale));
    if (self->bus == NULL) {
        powercap_window_show_toast(self, "powercapd is not running (system D-Bus)");
        return;
    }
    WeakPayload *payload = g_new0(WeakPayload, 1);
    g_weak_ref_init(&payload->weak, G_OBJECT(self));
    g_dbus_connection_call(self->bus, PC_DBUS_NAME, PC_DBUS_PATH, PC_DBUS_IFACE,
                           "SetLimitWatts", g_variant_new("(d)", watts),
                           NULL, G_DBUS_CALL_FLAGS_NONE, -1, self->cancellable,
                           on_call_ready, payload);
    char msg[128];
    snprintf(msg, sizeof(msg), "Requested %.0f W cap", watts);
    powercap_window_show_toast(self, msg);
    self->pending_watts = watts;
}

static void on_preset_clicked(GtkButton *button, gpointer user_data)
{
    PowercapWindow *self = POWERCAP_WINDOW(user_data);
    const char *label = gtk_button_get_label(button);
    if (strcmp(label, "Stock") == 0) {
        if (self->bus == NULL) {
            powercap_window_show_toast(self, "powercapd is not running (system D-Bus)");
            return;
        }
        WeakPayload *payload = g_new0(WeakPayload, 1);
        g_weak_ref_init(&payload->weak, G_OBJECT(self));
        g_dbus_connection_call(self->bus, PC_DBUS_NAME, PC_DBUS_PATH, PC_DBUS_IFACE,
                               "RestoreStock", NULL, NULL,
                               G_DBUS_CALL_FLAGS_NONE, -1, self->cancellable,
                               on_call_ready, payload);
        powercap_window_show_toast(self, "Restoring stock PL1/PL2…");
        return;
    }
    double w = g_ascii_strtod(label, NULL);
    gtk_range_set_value(GTK_RANGE(self->cap_scale), w);
}

static void on_scale_changed(GtkRange *range, gpointer user_data)
{
    PowercapWindow *self = POWERCAP_WINDOW(user_data);
    double w = gtk_range_get_value(range);
    char text[32];
    snprintf(text, sizeof(text), "%.0f W", w);
    gtk_label_set_text(self->cap_value, text);
}


/* Apply a GetStatus a{sv} payload to the window. Non-static so the UI test
 * can feed it the same variant the daemon marshals (Q3-02/Q3-05). */
void powercap_window_apply_status_variant(PowercapWindow *self, GVariant *ret)
{
    char mode[64] = "";
    char backend[160] = "";
    char verify[64] = "";
    double minw = 0.0;
    double maxw = 0.0;
    gboolean have_power_valid = FALSE;
    gboolean power_valid = FALSE;
    gboolean have_power_w = FALSE;
    double power_w = 0.0;
    gboolean partial = FALSE;
    GVariantIter *iter = NULL;
    g_variant_get(ret, "(a{sv})", &iter);
    const char *key = NULL;
    GVariant *val = NULL;
    while (g_variant_iter_next(iter, "{&sv}", &key, &val)) {
        if (strcmp(key, "LimitWatts") == 0) {
            set_row_value(self->row_limit, NULL, g_variant_get_string(val, NULL));
        } else if (strcmp(key, "Mode") == 0) {
            g_strlcpy(mode, g_variant_get_string(val, NULL), sizeof(mode));
        } else if (strcmp(key, "Backend") == 0) {
            g_strlcpy(backend, g_variant_get_string(val, NULL), sizeof(backend));
        } else if (strcmp(key, "Verify") == 0) {
            g_strlcpy(verify, g_variant_get_string(val, NULL), sizeof(verify));
        } else if (strcmp(key, "MinWatts") == 0) {
            minw = g_variant_get_double(val);
        } else if (strcmp(key, "MaxWatts") == 0) {
            maxw = g_variant_get_double(val);
        } else if (strcmp(key, "PowerValid") == 0) {
            have_power_valid = TRUE;
            power_valid = g_variant_get_boolean(val);
        } else if (strcmp(key, "PowerWatts") == 0) {
            have_power_w = TRUE;
            power_w = g_variant_get_double(val);
        } else if (strcmp(key, "Partial") == 0) {
            partial = g_variant_get_boolean(val);
        }
        g_variant_unref(val);
    }
    g_variant_iter_free(iter);
    /* R4-06/Q3-05: the daemon status payload is the SINGLE producer of the CPU
     * power row. Every payload decides the display: a valid finite nonnegative
     * value with PowerValid=true shows the value; absent, invalid or
     * non-finite fields show the em-dash — never 0 W, never stale text. */
    if (have_power_valid && power_valid && have_power_w &&
        power_w >= 0.0 && isfinite(power_w)) {
        char ptext[32];
        snprintf(ptext, sizeof(ptext), "%.1f W", power_w);
        set_row_value(self->row_cpu_power, self->badge_power, ptext);
    } else {
        set_row_value(self->row_cpu_power, self->badge_power, "—");
    }
    if (minw > 0.0 && maxw > minw &&
        (minw != self->min_watts || maxw != self->max_watts)) {
        self->min_watts = minw;
        self->max_watts = maxw;
        gtk_range_set_range(GTK_RANGE(self->cap_scale), minw, maxw);
    }
    if (mode[0] != '\0') {
        char subtitle[256];
        g_strlcpy(subtitle, mode, sizeof(subtitle));
        if (backend[0] != '\0') {
            g_strlcat(subtitle, " — ", sizeof(subtitle));
            g_strlcat(subtitle, backend, sizeof(subtitle));
        }
        set_row_value(self->row_mode, NULL, subtitle);
        gboolean locked = strcmp(mode, "read-only") == 0 ||
                          strcmp(verify, "locked-by-firmware") == 0 ||
                          strcmp(verify, "read-only") == 0 ||
                          strcmp(verify, "drift-detected") == 0 ||
                          strcmp(verify, "ambiguous") == 0 ||
                          strcmp(verify, "unavailable") == 0;
        if (locked) {
            char title[320];
            g_strlcpy(title, "Power writes are ", sizeof(title));
            g_strlcat(title, verify[0] != '\0' ? verify : "read-only", sizeof(title));
            g_strlcat(title, " (", sizeof(title));
            g_strlcat(title, backend[0] != '\0' ? backend : "unknown backend", sizeof(title));
            g_strlcat(title, ") — telemetry only.", sizeof(title));
            adw_banner_set_title(self->banner, title);
            adw_banner_set_revealed(self->banner, TRUE);
            gtk_widget_set_sensitive(GTK_WIDGET(self->apply_button), FALSE);
            gtk_widget_set_sensitive(GTK_WIDGET(self->cap_scale), FALSE);
        } else if (partial) {
            adw_banner_set_title(self->banner,
                                 "Cap partially applied on some zones — check powercapd log.");
            adw_banner_set_revealed(self->banner, TRUE);
            gtk_widget_set_sensitive(GTK_WIDGET(self->apply_button), TRUE);
            gtk_widget_set_sensitive(GTK_WIDGET(self->cap_scale), TRUE);
        } else {
            adw_banner_set_revealed(self->banner, FALSE);
            gtk_widget_set_sensitive(GTK_WIDGET(self->apply_button), TRUE);
            gtk_widget_set_sensitive(GTK_WIDGET(self->cap_scale), TRUE);
        }
    }
}

const char *powercap_window_cpu_power_text(PowercapWindow *self)
{
    return adw_action_row_get_subtitle(self->row_cpu_power);
}

static void on_status_ready(GObject *source, GAsyncResult *res, gpointer user_data)
{
    WeakPayload *payload = user_data;
    PowercapWindow *self = g_weak_ref_get(&payload->weak);
    if (self == NULL) {
        g_weak_ref_clear(&payload->weak);
        g_free(payload);
        return;
    }
    GError *error = NULL;
    GVariant *ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);
    if (ret == NULL) {
        g_error_free(error);
        g_object_unref(self);
        g_weak_ref_clear(&payload->weak);
        g_free(payload);
        return;
    }
    powercap_window_apply_status_variant(self, ret);
    g_variant_unref(ret);
    g_object_unref(self);
    g_weak_ref_clear(&payload->weak);
    g_free(payload);
}

static void refresh_status(PowercapWindow *self)
{
    if (self->bus == NULL) {
        return;
    }
    WeakPayload *payload = g_new0(WeakPayload, 1);
    g_weak_ref_init(&payload->weak, G_OBJECT(self));
    g_dbus_connection_call(self->bus, PC_DBUS_NAME, PC_DBUS_PATH, PC_DBUS_IFACE,
                           "GetStatus", NULL, G_VARIANT_TYPE("(a{sv})"),
                           G_DBUS_CALL_FLAGS_NONE, -1, self->cancellable,
                           on_status_ready, payload);
}

static gboolean on_telemetry_tick(gpointer user_data)
{
    PowercapWindow *self = POWERCAP_WINDOW(user_data);
    if (!gtk_widget_get_mapped(GTK_WIDGET(self))) {
        return G_SOURCE_CONTINUE;
    }
    if (self->telemetry_in_flight) {
        return G_SOURCE_CONTINUE;
    }
    self->telemetry_in_flight = TRUE;
    powercap_telemetry_async(&self->paths, self, self->cancellable,
                             (PowercapTelemetryCallback)powercap_window_on_telemetry);
    refresh_status(self);
    return G_SOURCE_CONTINUE;
}

static void on_mapped_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)object;
    (void)pspec;
    PowercapWindow *self = POWERCAP_WINDOW(user_data);
    if (gtk_widget_get_mapped(GTK_WIDGET(self))) {
        on_telemetry_tick(self);
    }
}

void powercap_window_telemetry_finished(PowercapWindow *self)
{
    self->telemetry_in_flight = FALSE;
}

static void powercap_window_dispose(GObject *object)
{
    PowercapWindow *self = POWERCAP_WINDOW(object);

    if (self->telemetry_source != 0) {
        g_source_remove(self->telemetry_source);
        self->telemetry_source = 0;
    }
    if (self->cancellable != NULL) {
        g_cancellable_cancel(self->cancellable);
        g_clear_object(&self->cancellable);
    }
    g_clear_object(&self->bus);

    G_OBJECT_CLASS(powercap_window_parent_class)->dispose(object);
}

static void powercap_window_class_init(PowercapWindowClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = powercap_window_dispose;
}

static void powercap_window_init(PowercapWindow *self)
{
    pc_paths_init(&self->paths);
    self->min_watts = 5.0;
    self->max_watts = 165.0;
    self->pending_watts = 0.0;
    self->telemetry_in_flight = FALSE;
    self->cancellable = g_cancellable_new();

    pc_rapl_zone z;
    if (pc_rapl_find_package(&self->paths, &z)) {
        double mn = pc_rapl_min_watts(&z);
        double mx = pc_rapl_max_watts(&z);
        if (mn > 0.0) {
            self->min_watts = mn;
        }
        if (mx > self->min_watts) {
            self->max_watts = mx;
        }
    }
    if (self->max_watts <= self->min_watts) {
        self->max_watts = self->min_watts + 1.0;
    }

    gtk_window_set_title(GTK_WINDOW(self), "PowerCap Monitor");

    AdwToolbarView *toolbar = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());

    AdwHeaderBar *header = ADW_HEADER_BAR(adw_header_bar_new());
    adw_toolbar_view_add_top_bar(toolbar, GTK_WIDGET(header));

    self->banner = ADW_BANNER(adw_banner_new(""));
    adw_banner_set_button_label(self->banner, "Run self-test");
    adw_toolbar_view_add_top_bar(toolbar, GTK_WIDGET(self->banner));

    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
    adw_toolbar_view_set_content(toolbar, GTK_WIDGET(page));

    self->toasts = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    adw_toast_overlay_set_child(self->toasts, GTK_WIDGET(toolbar));
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(self), GTK_WIDGET(self->toasts));

    AdwPreferencesGroup *cap_group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(cap_group, "CPU package power cap");
    adw_preferences_group_set_description(cap_group,
        "Applied to Intel RAPL PL1/PL2; PL4 peak limit is always preserved.");
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(cap_group));

    GtkWidget *scale_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_top(scale_box, 6);
    gtk_widget_set_margin_bottom(scale_box, 6);
    gtk_widget_set_margin_start(scale_box, 12);
    gtk_widget_set_margin_end(scale_box, 12);
    self->cap_scale = GTK_SCALE(gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL,
                                                         self->min_watts, self->max_watts, 1.0));
    gtk_widget_set_hexpand(GTK_WIDGET(self->cap_scale), TRUE);
    gtk_range_set_value(GTK_RANGE(self->cap_scale), self->min_watts);
    g_signal_connect(self->cap_scale, "value-changed", G_CALLBACK(on_scale_changed), self);
    gtk_box_append(GTK_BOX(scale_box), GTK_WIDGET(self->cap_scale));
    self->cap_value = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(self->cap_value), "numeric");
    gtk_box_append(GTK_BOX(scale_box), GTK_WIDGET(self->cap_value));
    adw_preferences_group_add(cap_group, GTK_WIDGET(scale_box));

    self->preset_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6));
    gtk_widget_set_margin_start(GTK_WIDGET(self->preset_box), 12);
    gtk_widget_set_margin_end(GTK_WIDGET(self->preset_box), 12);
    gtk_widget_set_margin_bottom(GTK_WIDGET(self->preset_box), 6);
    for (int i = 0; kPresetWatts[i] != NULL; i++) {
        GtkButton *b = GTK_BUTTON(gtk_button_new_with_label(kPresetWatts[i]));
        g_signal_connect(b, "clicked", G_CALLBACK(on_preset_clicked), self);
        gtk_box_append(self->preset_box, GTK_WIDGET(b));
    }
    adw_preferences_group_add(cap_group, GTK_WIDGET(self->preset_box));

    self->apply_button = GTK_BUTTON(gtk_button_new_with_label("Apply"));
    gtk_widget_add_css_class(GTK_WIDGET(self->apply_button), "suggested-action");
    g_signal_connect(self->apply_button, "clicked", G_CALLBACK(on_apply_clicked), self);
    GtkWidget *apply_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_halign(apply_box, GTK_ALIGN_END);
    gtk_widget_set_margin_end(apply_box, 12);
    gtk_widget_set_margin_bottom(apply_box, 12);
    gtk_box_append(GTK_BOX(apply_box), GTK_WIDGET(self->apply_button));
    adw_preferences_group_add(cap_group, GTK_WIDGET(apply_box));

    AdwPreferencesGroup *tel_group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(tel_group, "Live telemetry");
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(tel_group));

    self->row_cpu_temp = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_cpu_temp), "CPU temperature");
    self->badge_cpu_temp = GTK_LABEL(gtk_label_new("—"));
    gtk_widget_add_css_class(GTK_WIDGET(self->badge_cpu_temp), "pc-badge");
    gtk_widget_add_css_class(GTK_WIDGET(self->badge_cpu_temp), "numeric");
    adw_action_row_add_suffix(self->row_cpu_temp, GTK_WIDGET(self->badge_cpu_temp));
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_cpu_temp));

    self->row_nvme_temp = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_nvme_temp), "NVMe temperature");
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_nvme_temp));

    self->row_cpu_freq = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_cpu_freq), "CPU frequency (avg / peak)");
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_cpu_freq));

    self->row_cpu_power = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_cpu_power), "CPU package power");
    self->badge_power = GTK_LABEL(gtk_label_new("—"));
    gtk_widget_add_css_class(GTK_WIDGET(self->badge_power), "pc-badge");
    gtk_widget_add_css_class(GTK_WIDGET(self->badge_power), "numeric");
    adw_action_row_add_suffix(self->row_cpu_power, GTK_WIDGET(self->badge_power));
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_cpu_power));

    self->row_fan = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_fan), "Fan speed");
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_fan));

    self->row_gpu = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_gpu), "Discrete GPU");
    self->badge_gpu = GTK_LABEL(gtk_label_new("—"));
    gtk_widget_add_css_class(GTK_WIDGET(self->badge_gpu), "pc-badge");
    gtk_widget_add_css_class(GTK_WIDGET(self->badge_gpu), "numeric");
    adw_action_row_add_suffix(self->row_gpu, GTK_WIDGET(self->badge_gpu));
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_gpu));

    self->row_limit = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_limit), "Enforced cap (PL1/PL2, PL4 preserved)");
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_limit));

    self->row_mode = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row_mode), "Mode");
    adw_preferences_group_add(tel_group, GTK_WIDGET(self->row_mode));

    self->bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, self->cancellable, NULL);

    if (self->bus == NULL) {
        pc_mode mode = pc_capability_mode(&self->paths);
        powercap_window_set_readonly(self, mode == PC_MODE_READONLY);
    } else {
        set_row_value(self->row_mode, NULL, "detecting via powercapd…");
    }

    refresh_status(self);
    g_signal_connect(self, "notify::mapped", G_CALLBACK(on_mapped_changed), self);
    self->telemetry_source = g_timeout_add(PC_TELEMETRY_INTERVAL_MS, on_telemetry_tick, self);
    on_telemetry_tick(self);
}

PowercapWindow *powercap_window_new(AdwApplication *app)
{
    return g_object_new(POWERCAP_TYPE_WINDOW, "application", app, NULL);
}

void powercap_window_set_readonly(PowercapWindow *self, gboolean readonly_mode)
{
    if (readonly_mode) {
        adw_banner_set_title(self->banner,
            "Read-only mode: power writes unavailable in this session — telemetry only.");
        adw_banner_set_revealed(self->banner, TRUE);
        gtk_widget_set_sensitive(GTK_WIDGET(self->apply_button), FALSE);
        gtk_widget_set_sensitive(GTK_WIDGET(self->cap_scale), FALSE);
        set_row_value(self->row_mode, NULL, "read-only (firmware-locked)");
    } else {
        adw_banner_set_revealed(self->banner, FALSE);
        gtk_widget_set_sensitive(GTK_WIDGET(self->apply_button), TRUE);
        gtk_widget_set_sensitive(GTK_WIDGET(self->cap_scale), TRUE);
        set_row_value(self->row_mode, NULL, "full (RAPL writable via powercapd)");
    }
}

void powercap_window_show_toast(PowercapWindow *self, const char *message)
{
    adw_toast_overlay_add_toast(self->toasts, adw_toast_new(message));
}

void powercap_window_on_telemetry(PowercapWindow *self, const PowercapTelemetry *t)
{
    char text[128];
    if (t->have_cpu_temp) {
        snprintf(text, sizeof(text), "%.1f °C", t->cpu_temp_c);
        set_row_value(self->row_cpu_temp, self->badge_cpu_temp, text);
        if (t->cpu_temp_c >= 90.0) {
            gtk_widget_add_css_class(GTK_WIDGET(self->badge_cpu_temp), "error");
        } else {
            gtk_widget_remove_css_class(GTK_WIDGET(self->badge_cpu_temp), "error");
        }
    } else {
        gtk_widget_remove_css_class(GTK_WIDGET(self->badge_cpu_temp), "error");
        set_row_value(self->row_cpu_temp, self->badge_cpu_temp, "—");
    }
    if (t->have_nvme_temp) {
        snprintf(text, sizeof(text), "%.1f °C", t->nvme_temp_c);
        set_row_value(self->row_nvme_temp, NULL, text);
    } else {
        set_row_value(self->row_nvme_temp, NULL, "—");
    }
    if (t->avg_mhz > 0 || t->peak_mhz > 0) {
        snprintf(text, sizeof(text), "%d / %d MHz", t->avg_mhz, t->peak_mhz);
    } else {
        snprintf(text, sizeof(text), "—");
    }
    set_row_value(self->row_cpu_freq, NULL, text);
    /* R4-06: local telemetry never touches the CPU power row — power comes only
     * from the daemon's GetStatus payload (see powercap_window_apply_status_variant) */
    (void)t->have_power;
    (void)t->cpu_power_w;
    if (t->fan_count > 0) {
        snprintf(text, sizeof(text), "%d RPM", t->fan_rpm_max);
        set_row_value(self->row_fan, NULL, text);
    } else {
        set_row_value(self->row_fan, NULL, "—");
    }
    if (t->gpu_count > 0) {
        if (t->gpu_d3cold) {
            set_row_value(self->row_gpu, self->badge_gpu, "Sleeping (D3cold)");
        } else if (t->have_gpu_power) {
            snprintf(text, sizeof(text), "%.1f W", t->gpu_power_w);
            set_row_value(self->row_gpu, self->badge_gpu, text);
        } else {
            set_row_value(self->row_gpu, self->badge_gpu, "Active");
        }
    } else {
        set_row_value(self->row_gpu, self->badge_gpu, "None");
    }
    if (t->have_limit) {
        snprintf(text, sizeof(text), "%.1f W (PL4 %.1f W preserved)",
                 t->pl1_w, t->pl4_w);
        set_row_value(self->row_limit, NULL, text);
    }
}
