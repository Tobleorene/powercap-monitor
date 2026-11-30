#define _GNU_SOURCE

#include "telemetry.h"
#include "window.h"

#include <string.h>
#include <time.h>

typedef struct {
    pc_paths paths;
    gpointer window;
    GCancellable *cancellable;
    PowercapTelemetryCallback cb;
    PowercapEnergySample *energy;
    PowercapEnergySample prev;
} TelemetryState;

static void telemetry_task(GTask *task, gpointer source_object, gpointer task_data,
                           GCancellable *cancellable)
{
    (void)source_object;
    TelemetryState *st = task_data;

    if (g_cancellable_is_cancelled(cancellable)) {
        g_task_return_pointer(task, NULL, NULL);
        return;
    }

    PowercapTelemetry *t = g_new0(PowercapTelemetry, 1);

    double temp = 0.0;
    if (pc_thermal_package_temp(&st->paths, &temp)) {
        t->have_cpu_temp = TRUE;
        t->cpu_temp_c = temp;
    }
    double nvme = 0.0;
    if (pc_thermal_nvme_max_temp(&st->paths, &nvme)) {
        t->have_nvme_temp = TRUE;
        t->nvme_temp_c = nvme;
    }
    t->avg_mhz = pc_cpu_avg_freq_mhz(&st->paths);
    t->peak_mhz = pc_cpu_peak_freq_mhz(&st->paths);

    pc_rapl_zone z;
    bool have_z = pc_rapl_find_package(&st->paths, &z);
    if (have_z && z.has_energy) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double now_s = (double)now.tv_sec + (double)now.tv_nsec / 1e9;
        t->have_energy = TRUE;
        t->cur_energy_uj = z.energy_uj;
        t->cur_max_range_uj = z.max_energy_range_uj;
        t->cur_ts = now_s;
        if (st->prev.primed) {
            double dt = now_s - st->prev.ts;
            double w = pc_energy_power_w(st->prev.energy_uj, z.energy_uj,
                                         z.max_energy_range_uj, dt);
            if (w >= 0.0) {
                t->have_power = TRUE;
                t->cpu_power_w = w;
            }
        }
    }
    if (have_z) {
        t->have_limit = TRUE;
        t->pl1_w = (double)z.pl1_uw / 1000000.0;
        t->pl4_w = (double)z.pl4_uw / 1000000.0;
    }

    int64_t fans[8];
    t->fan_count = pc_thermal_fan_rpms(&st->paths, fans, 8);
    t->fan_rpm_max = 0;
    for (int i = 0; i < t->fan_count; i++) {
        if (fans[i] > t->fan_rpm_max) {
            t->fan_rpm_max = (int)fans[i];
        }
    }

    pc_gpu gpus[8];
    t->gpu_count = pc_gpu_discover(&st->paths, gpus, 8);
    if (t->gpu_count > 0) {
        pc_gpu_power_state gst = pc_gpu_d3cold_state(&st->paths, &gpus[0]);
        if (gst == PC_GPU_POWER_D3COLD) {
            t->gpu_d3cold = TRUE;
        } else if (gst == PC_GPU_POWER_OK) {
            double w = 0.0;
            if (pc_gpu_read_power(&st->paths, &gpus[0], &w) == PC_GPU_POWER_OK) {
                t->have_gpu_power = TRUE;
                t->gpu_power_w = w;
            }
        }
    }

    if (g_cancellable_is_cancelled(cancellable)) {
        g_free(t);
        g_task_return_pointer(task, NULL, NULL);
        return;
    }
    g_task_return_pointer(task, t, g_free);
}

static void telemetry_done(GObject *source, GAsyncResult *res, gpointer user_data)
{
    (void)source;
    TelemetryState *st = user_data;
    GCancellable *c = g_task_get_cancellable(G_TASK(res));
    PowercapTelemetry *t = g_task_propagate_pointer(G_TASK(res), NULL);
    if (c != NULL && g_cancellable_is_cancelled(c)) {
        g_free(t);
        return;
    }
    if (t == NULL) {
        return;
    }
    if (t->have_energy && st->energy != NULL) {
        st->energy->energy_uj = t->cur_energy_uj;
        st->energy->max_range_uj = t->cur_max_range_uj;
        st->energy->ts = t->cur_ts;
        st->energy->primed = TRUE;
    }
    PowercapWindow *self = POWERCAP_WINDOW(st->window);
    powercap_window_telemetry_finished(self);
    st->cb(self, t);
    g_free(t);
}

void powercap_telemetry_async(const pc_paths *paths, gpointer window,
                              GCancellable *cancellable,
                              PowercapEnergySample *energy,
                              PowercapTelemetryCallback cb)
{
    TelemetryState *st = g_new0(TelemetryState, 1);
    st->paths = *paths;
    st->window = window;
    st->cancellable = cancellable;
    st->cb = cb;
    st->energy = energy;
    if (energy != NULL) {
        st->prev = *energy;
    }
    GTask *task = g_task_new(NULL, cancellable, telemetry_done, st);
    g_task_set_task_data(task, st, g_free);
    g_task_run_in_thread(task, telemetry_task);
    g_object_unref(task);
}
