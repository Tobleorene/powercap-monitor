#define _GNU_SOURCE

#include "pc_core.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
    bool nonroot = geteuid() != 0;
    if (mode == PC_MODE_FULL) {
        emit(&buf, &len, "- capability mode: full (RAPL writable)\n");
    } else if (nonroot) {
        emit(&buf, &len,
             "- capability mode: read-only for this user (uid %ld, non-root); root powercapd performs writes\n",
             (long)geteuid());
    } else {
        emit(&buf, &len, "- capability mode: read-only (firmware-locked or absent)\n");
    }

    pc_rapl_system sys;
    int nz = pc_rapl_scan(p, &sys);
    if (nz > 0) {
        char backend[160];
        pc_rapl_backend_summary(&sys, backend, sizeof(backend));
        emit(&buf, &len, "\n## RAPL backend: %s (%d package zone%s)", backend, nz,
             nz == 1 ? "" : "s");
        if (nonroot && strcmp(backend, "Firmware-Locked (Read-Only)") == 0) {
            emit(&buf, &len,
                 " — seen by non-root uid %ld: permission-limited, not necessarily a firmware lock (check powercapd GetStatus)",
                 (long)geteuid());
        }
        emit(&buf, &len, "\n\n");
        emit(&buf, &len, "| zone | backend | verify | PL1 | PL2 | PL4 (preserved) | bounds | energy |\n");
        emit(&buf, &len, "|---|---|---|---|---|---|---|---|\n");
        for (int i = 0; i < nz; i++) {
            const pc_rapl_zone *z = &sys.zones[i];
            char base[PC_NAME_MAX];
            const char *slash = strrchr(z->dir, '/');
            pc_copy(base, sizeof(base), slash != NULL ? slash + 1 : z->dir);
            emit(&buf, &len, "| `%s` | %s | %s | %.1f W | %.1f W | %.1f W | %.1f .. %.1f W | %s%llu |\n",
                 base, z->backend, pc_rapl_verify_str(z->verify),
                 (double)z->pl1_uw / 1000000.0, (double)z->pl2_uw / 1000000.0,
                 (double)z->pl4_uw / 1000000.0,
                 pc_rapl_min_watts(z), pc_rapl_max_watts(z),
                 z->has_energy ? "" : "n/a ",
                 (unsigned long long)z->energy_uj);
        }
        if (sys.energy_idx >= 0) {
            const pc_rapl_zone *ez = &sys.zones[sys.energy_idx];
            emit(&buf, &len, "\n- telemetry zone: `%s` (energy_uj %llu, range %llu)\n",
                 strrchr(ez->dir, '/') != NULL ? strrchr(ez->dir, '/') + 1 : ez->dir,
                 (unsigned long long)ez->energy_uj, (unsigned long long)ez->max_energy_range_uj);
        }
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
    int64_t orig_pl1 = 0;
    int64_t orig_pl2 = 0;
    if (pc_state_load(p, &limit_uw, &orig_pl4, &orig_pl1, &orig_pl2)) {
        emit(&buf, &len,
             "\n## persisted state\n\n- limit_uw=%lld (%.1f W)\n- orig_pl4_uw=%lld (%.1f W)\n"
             "- orig_pl1_uw=%lld (%.1f W)\n- orig_pl2_uw=%lld (%.1f W)\n",
             (long long)limit_uw, (double)limit_uw / 1000000.0,
             (long long)orig_pl4, (double)orig_pl4 / 1000000.0,
             (long long)orig_pl1, (double)orig_pl1 / 1000000.0,
             (long long)orig_pl2, (double)orig_pl2 / 1000000.0);
    }

    emit(&buf, &len, "\n");
    return buf;
}
