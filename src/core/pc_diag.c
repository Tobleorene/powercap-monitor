#define _GNU_SOURCE

#include "pc_core.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static void emit(char **buf, size_t *len, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    size_t need = (size_t)n + 1;
    char *nb = realloc(*buf, *len + need);
    if (nb == NULL) {
        return;
    }
    *buf = nb;
    va_start(ap, fmt);
    vsnprintf(*buf + *len, need, fmt, ap);
    va_end(ap);
    *len += (size_t)n;
}

char *pc_diag_report(const pc_paths *p, const char *display_backend)
{
    char *buf = malloc(1);
    size_t len = 0;
    if (buf == NULL) {
        return NULL;
    }
    buf[0] = '\0';

    emit(&buf, &len, "# powercap-monitor diagnostic report\n\n");
    emit(&buf, &len, "- Display Backend: %s\n",
         display_backend != NULL ? display_backend : "unknown (daemon)");
    emit(&buf, &len, "- sysfs root: `%s`\n", p->sysfs_root);
    emit(&buf, &len, "- state dir: `%s`\n", p->state_dir);

    pc_mode mode = pc_capability_mode(p);
    emit(&buf, &len, "- capability mode: %s\n",
         mode == PC_MODE_FULL ? "full (RAPL writable)" : "read-only (firmware-locked or absent)");

    pc_rapl_zone z;
    if (pc_rapl_find_package(p, &z)) {
        emit(&buf, &len, "\n## RAPL package zone `%s` (%s)\n\n", z.name, z.dir);
        emit(&buf, &len, "| field | value |\n|---|---|\n");
        emit(&buf, &len, "| PL1 (long_term) | %.1f W / %lld us |\n",
             (double)z.pl1_uw / 1000000.0, (long long)z.pl1_time_us);
        emit(&buf, &len, "| PL2 (short_term) | %.1f W / %lld us |\n",
             (double)z.pl2_uw / 1000000.0, (long long)z.pl2_time_us);
        emit(&buf, &len, "| PL4 (peak_power, preserved) | %.1f W |\n",
             (double)z.pl4_uw / 1000000.0);
        emit(&buf, &len, "| bounds | %.1f W .. %.1f W |\n",
             pc_rapl_min_watts(&z), pc_rapl_max_watts(&z));
        emit(&buf, &len, "| energy_uj | %llu (range %llu) |\n",
             (unsigned long long)z.energy_uj, (unsigned long long)z.max_energy_range_uj);
    } else {
        emit(&buf, &len, "\n## RAPL: no package zone found\n\n");
    }

    double temp = 0.0;
    if (pc_thermal_package_temp(p, &temp)) {
        emit(&buf, &len, "- CPU package temp: %.1f C\n", temp);
    }
    double nvme = 0.0;
    if (pc_thermal_nvme_max_temp(p, &nvme)) {
        emit(&buf, &len, "- NVMe max temp: %.1f C\n", nvme);
    }
    emit(&buf, &len, "- CPU freq: avg %d MHz, peak %d MHz\n",
         pc_cpu_avg_freq_mhz(p), pc_cpu_peak_freq_mhz(p));

    int64_t fans[8];
    int nf = pc_thermal_fan_rpms(p, fans, 8);
    if (nf > 0) {
        emit(&buf, &len, "- fan RPM:");
        for (int i = 0; i < nf; i++) {
            emit(&buf, &len, " %lld", (long long)fans[i]);
        }
        emit(&buf, &len, "\n");
    }

    pc_gpu gpus[8];
    int ng = pc_gpu_discover(p, gpus, 8);
    emit(&buf, &len, "\n## GPUs (%d)\n\n", ng);
    for (int i = 0; i < ng; i++) {
        pc_gpu_power_state st = pc_gpu_d3cold_state(p, &gpus[i]);
        const char *sname = st == PC_GPU_POWER_OK ? "active" :
                            st == PC_GPU_POWER_D3COLD ? "suspended (D3cold)" : "unknown";
        emit(&buf, &len, "- `%s` vendor 0x%04x runtime_status=%s (%s)\n",
             gpus[i].addr, gpus[i].vendor, sname,
             st == PC_GPU_POWER_D3COLD ? "dGPU asleep, 0 W, not woken" : "checked");
    }

    int64_t limit_uw = 0;
    int64_t orig_pl4 = 0;
    if (pc_state_load(p, &limit_uw, &orig_pl4)) {
        emit(&buf, &len, "\n## persisted state\n\n- limit_uw=%lld (%.1f W)\n- orig_pl4_uw=%lld (%.1f W)\n",
             (long long)limit_uw, (double)limit_uw / 1000000.0,
             (long long)orig_pl4, (double)orig_pl4 / 1000000.0);
    }

    emit(&buf, &len, "\n");
    return buf;
}
