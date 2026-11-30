#ifndef POWERCAP_TELEMETRY_H
#define POWERCAP_TELEMETRY_H

#include <gio/gio.h>
#include <glib.h>

#include "pc_core.h"

typedef struct {
    gboolean have_cpu_temp;
    double cpu_temp_c;
    gboolean have_nvme_temp;
    double nvme_temp_c;
    int avg_mhz;
    int peak_mhz;
    gboolean have_power;
    double cpu_power_w;
    gboolean have_energy;
    uint64_t cur_energy_uj;
    uint64_t cur_max_range_uj;
    double cur_ts;
    int fan_count;
    int fan_rpm_max;
    int gpu_count;
    gboolean gpu_d3cold;
    gboolean have_gpu_power;
    double gpu_power_w;
    gboolean have_limit;
    double pl1_w;
    double pl4_w;
} PowercapTelemetry;

struct _PowercapWindow;
typedef void (*PowercapTelemetryCallback)(struct _PowercapWindow *win,
                                          const PowercapTelemetry *t);

/* Persistent energy-delta state, owned by the GTK main thread (PowercapWindow).
 * Copied into each per-task TelemetryState before the worker starts; the fresh
 * sample is committed back here from telemetry_done() on the main thread. */
typedef struct {
    uint64_t energy_uj;
    uint64_t max_range_uj;
    double ts;
    gboolean primed;
} PowercapEnergySample;

void powercap_telemetry_async(const pc_paths *paths, gpointer window,
                              GCancellable *cancellable,
                              PowercapEnergySample *energy,
                              PowercapTelemetryCallback cb);
void powercap_window_on_telemetry(struct _PowercapWindow *self, const PowercapTelemetry *t);

#endif
