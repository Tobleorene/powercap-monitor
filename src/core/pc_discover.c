#define _GNU_SOURCE

#include "pc_core.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PC_DIRENT_MAX 256

static int list_matching(const char *dirpath, const char *prefix, char out[][PC_DIRENT_MAX],
                         int max)
{
    DIR *d = opendir(dirpath);
    if (d == NULL) {
        return 0;
    }
    int count = 0;
    const struct dirent *de;
    while ((de = readdir(d)) != NULL && count < max) {
        if (de->d_name[0] == '.') {
            continue;
        }
        if (prefix != NULL && strncmp(de->d_name, prefix, strlen(prefix)) != 0) {
            continue;
        }
        pc_copy(out[count], PC_DIRENT_MAX, de->d_name);
        count++;
    }
    closedir(d);
    return count;
}

static bool read_into(const char *dir, const char *file, char *buf, size_t bufsz)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), dir, file) != 0) {
        return false;
    }
    return pc_read_text(path, buf, bufsz);
}

static bool read_i64_into(const char *dir, const char *file, int64_t *out)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), dir, file) != 0) {
        return false;
    }
    return pc_read_i64(path, out);
}

static bool write_into(const char *dir, const char *file, const char *text)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), dir, file) != 0) {
        return false;
    }
    return pc_write_text(path, text);
}

static bool entry_is_cpuN(const char *name)
{
    if (strncmp(name, "cpu", 3) != 0 || name[3] == '\0') {
        return false;
    }
    for (const char *c = name + 3; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') {
            return false;
        }
    }
    return true;
}

int pc_cpu_policies(const pc_paths *p, pc_policy *out, int max)
{
    char cpufreq[PC_PATH_MAX];
    if (pc_join(cpufreq, sizeof(cpufreq), p->sysfs_root, "devices/system/cpu/cpufreq") != 0) {
        return 0;
    }
    char names[64][PC_DIRENT_MAX];
    char dirs[64][PC_PATH_MAX];
    memset(dirs, 0, sizeof(dirs));
    int n = list_matching(cpufreq, "policy", names, 64);
    if (n == 0) {
        char cpuroot[PC_PATH_MAX];
        if (pc_join(cpuroot, sizeof(cpuroot), p->sysfs_root, "devices/system/cpu") != 0) {
            return 0;
        }
        char entries[64][PC_DIRENT_MAX];
        int ne = list_matching(cpuroot, NULL, entries, 64);
        for (int i = 0; i < ne && n < 64; i++) {
            if (!entry_is_cpuN(entries[i])) {
                continue;
            }
            char cand[PC_PATH_MAX];
            if (pc_join(cand, sizeof(cand), cpuroot, entries[i]) != 0) {
                continue;
            }
            if (pc_join(cand, sizeof(cand), cand, "cpufreq") != 0 || !pc_path_is_dir(cand)) {
                continue;
            }
            pc_copy(names[n], PC_DIRENT_MAX, entries[i]);
            pc_copy(dirs[n], PC_PATH_MAX, cand);
            n++;
        }
    }
    if (n > max) {
        n = max;
    }
    for (int i = 0; i < n; i++) {
        char dir[PC_PATH_MAX];
        if (dirs[i][0] != '\0') {
            pc_copy(dir, sizeof(dir), dirs[i]);
        } else if (pc_join(dir, sizeof(dir), cpufreq, names[i]) != 0) {
            continue;
        }
        pc_policy *pol = &out[i];
        memset(pol, 0, sizeof(*pol));
        pc_copy(pol->name, sizeof(pol->name), names[i]);
        pc_copy(pol->path, sizeof(pol->path), dir);
        read_into(dir, "scaling_driver", pol->driver, sizeof(pol->driver));
        read_into(dir, "scaling_governor", pol->governor, sizeof(pol->governor));
        read_into(dir, "energy_performance_preference", pol->epp, sizeof(pol->epp));
        if (!read_i64_into(dir, "scaling_cur_freq", &pol->cur_khz)) {
            pol->cur_khz = 0;
        }
        if (!read_i64_into(dir, "scaling_min_freq", &pol->min_khz)) {
            pol->min_khz = 0;
        }
        if (!read_i64_into(dir, "scaling_max_freq", &pol->max_khz)) {
            pol->max_khz = 0;
        }
        if (!read_i64_into(dir, "cpuinfo_min_freq", &pol->cinfo_min_khz)) {
            pol->cinfo_min_khz = 0;
        }
        if (!read_i64_into(dir, "cpuinfo_max_freq", &pol->cinfo_max_khz)) {
            pol->cinfo_max_khz = 0;
        }
    }
    return n;
}

static bool cpu_root_file(const pc_paths *p, const char *rel, const char *text)
{
    char path[PC_PATH_MAX];
    char base[PC_PATH_MAX];
    if (pc_join(base, sizeof(base), p->sysfs_root, "devices/system/cpu") != 0) {
        return false;
    }
    if (pc_join(path, sizeof(path), base, rel) != 0) {
        return false;
    }
    return pc_write_text(path, text);
}

bool pc_cpu_set_no_turbo(const pc_paths *p, bool turbo_on)
{
    return cpu_root_file(p, "intel_pstate/no_turbo", turbo_on ? "0" : "1");
}

bool pc_cpu_set_hwp_dynamic_boost(const pc_paths *p, bool on)
{
    return cpu_root_file(p, "intel_pstate/hwp_dynamic_boost", on ? "1" : "0");
}

bool pc_cpu_set_boost(const pc_paths *p, bool on)
{
    return cpu_root_file(p, "cpufreq/boost", on ? "1" : "0");
}

bool pc_cpu_set_governor(const pc_paths *p, const char *gov)
{
    pc_policy pols[64];
    int n = pc_cpu_policies(p, pols, 64);
    bool ok = n > 0;
    for (int i = 0; i < n; i++) {
        if (!write_into(pols[i].path, "scaling_governor", gov)) {
            ok = false;
        }
    }
    return ok;
}

bool pc_cpu_set_epp(const pc_paths *p, const char *epp)
{
    pc_policy pols[64];
    int n = pc_cpu_policies(p, pols, 64);
    bool any = false;
    for (int i = 0; i < n; i++) {
        char path[PC_PATH_MAX];
        if (pc_join(path, sizeof(path), pols[i].path, "energy_performance_preference") == 0 &&
            pc_path_exists(path)) {
            if (pc_write_text(path, epp)) {
                any = true;
            }
        }
    }
    return any;
}

bool pc_cpu_apply_min_floor(const pc_paths *p, int64_t target_khz)
{
    pc_policy pols[64];
    int n = pc_cpu_policies(p, pols, 64);
    bool any = false;
    for (int i = 0; i < n; i++) {
        int64_t lo = pols[i].cinfo_min_khz > 0 ? pols[i].cinfo_min_khz : 0;
        int64_t hi = pols[i].cinfo_max_khz > 0 ? pols[i].cinfo_max_khz : target_khz;
        if (hi < lo) {
            hi = lo;
        }
        int64_t floor_khz = pc_clamp_i64(target_khz, lo, hi);
        char val[32];
        snprintf(val, sizeof(val), "%lld", (long long)floor_khz);
        if (write_into(pols[i].path, "scaling_min_freq", val)) {
            any = true;
        }
    }
    return any;
}

int pc_cpu_avg_freq_mhz(const pc_paths *p)
{
    pc_policy pols[64];
    int n = pc_cpu_policies(p, pols, 64);
    if (n <= 0) {
        return 0;
    }
    int64_t sum = 0;
    for (int i = 0; i < n; i++) {
        sum += pols[i].cur_khz;
    }
    return (int)((sum / n) / 1000);
}

int pc_cpu_peak_freq_mhz(const pc_paths *p)
{
    pc_policy pols[64];
    int n = pc_cpu_policies(p, pols, 64);
    int64_t peak = 0;
    for (int i = 0; i < n; i++) {
        if (pols[i].cur_khz > peak) {
            peak = pols[i].cur_khz;
        }
    }
    return (int)(peak / 1000);
}

static const char *const kCpuTempChips[] = {
    "coretemp", "x86_pkg_temp", "k10temp", "zenpower", NULL
};

int pc_thermal_sensors(const pc_paths *p, pc_sensor *out, int max)
{
    char hwmon[PC_PATH_MAX];
    if (pc_join(hwmon, sizeof(hwmon), p->sysfs_root, "class/hwmon") != 0) {
        return 0;
    }
    char names[64][PC_DIRENT_MAX];
    int nh = list_matching(hwmon, "hwmon", names, 64);
    int count = 0;
    for (int i = 0; i < nh && count < max; i++) {
        char dir[PC_PATH_MAX];
        if (pc_join(dir, sizeof(dir), hwmon, names[i]) != 0) { continue; }
        char chip[128] = "";
        read_into(dir, "name", chip, sizeof(chip));
        char inputs[64][PC_DIRENT_MAX];
        int ni = list_matching(dir, "temp", inputs, 64);
        for (int j = 0; j < ni && count < max; j++) {
            const char *suffix = strstr(inputs[j], "_input");
            if (suffix == NULL) {
                continue;
            }
            char label_file[PC_DIRENT_MAX + 16];
            size_t base_len = (size_t)(suffix - inputs[j]);
            if (base_len > sizeof(label_file) - sizeof("_label")) {
                base_len = sizeof(label_file) - sizeof("_label");
            }
            memcpy(label_file, inputs[j], base_len);
            memcpy(label_file + base_len, "_label", sizeof("_label"));
            char label[128];
            if (!read_into(dir, label_file, label, sizeof(label))) {
                pc_copy(label, sizeof(label), inputs[j]);
            }
            char path[PC_PATH_MAX];
            if (pc_join(path, sizeof(path), dir, inputs[j]) != 0) {
                continue;
            }
            int64_t millideg = 0;
            if (!pc_read_i64(path, &millideg)) {
                continue;
            }
            pc_sensor *s = &out[count++];
            pc_copy(s->chip, sizeof(s->chip), chip);
            pc_copy(s->label, sizeof(s->label), label);
            s->temp_c = (double)millideg / 1000.0;
        }
    }
    return count;
}

bool pc_thermal_package_temp(const pc_paths *p, double *out)
{
    pc_sensor sensors[64];
    int n = pc_thermal_sensors(p, sensors, 64);
    for (int i = 0; i < n; i++) {
        bool cpu_chip = false;
        for (int k = 0; kCpuTempChips[k] != NULL; k++) {
            if (strcmp(sensors[i].chip, kCpuTempChips[k]) == 0) {
                cpu_chip = true;
                break;
            }
        }
        if (!cpu_chip) {
            continue;
        }
        if (strncmp(sensors[i].label, "Package id", 10) == 0 ||
            strcmp(sensors[i].label, "Package") == 0 ||
            strcmp(sensors[i].label, "Tctl") == 0 ||
            strcmp(sensors[i].label, "Tdie") == 0) {
            *out = sensors[i].temp_c;
            return true;
        }
    }
    for (int i = 0; i < n; i++) {
        for (int k = 0; kCpuTempChips[k] != NULL; k++) {
            if (strcmp(sensors[i].chip, kCpuTempChips[k]) == 0) {
                *out = sensors[i].temp_c;
                return true;
            }
        }
    }
    return false;
}

bool pc_thermal_nvme_max_temp(const pc_paths *p, double *out)
{
    pc_sensor sensors[64];
    int n = pc_thermal_sensors(p, sensors, 64);
    bool found = false;
    double best = 0.0;
    for (int i = 0; i < n; i++) {
        if (strcmp(sensors[i].chip, "nvme") == 0) {
            if (!found || sensors[i].temp_c > best) {
                best = sensors[i].temp_c;
                found = true;
            }
        }
    }
    if (found) {
        *out = best;
    }
    return found;
}

int pc_thermal_fan_rpms(const pc_paths *p, int64_t *out, int max)
{
    char hwmon[PC_PATH_MAX];
    if (pc_join(hwmon, sizeof(hwmon), p->sysfs_root, "class/hwmon") != 0) {
        return 0;
    }
    char names[64][PC_DIRENT_MAX];
    int nh = list_matching(hwmon, "hwmon", names, 64);
    int count = 0;
    for (int i = 0; i < nh && count < max; i++) {
        char dir[PC_PATH_MAX];
        if (pc_join(dir, sizeof(dir), hwmon, names[i]) != 0) { continue; }
        char inputs[64][PC_DIRENT_MAX];
        int ni = list_matching(dir, "fan", inputs, 64);
        for (int j = 0; j < ni && count < max; j++) {
            if (strstr(inputs[j], "_input") == NULL) {
                continue;
            }
            int64_t rpm = 0;
            if (read_i64_into(dir, inputs[j], &rpm) && rpm > 0) {
                out[count++] = rpm;
            }
        }
    }
    return count;
}

static uint32_t parse_hex32(const char *s)
{
    if (s == NULL) {
        return 0;
    }
    return (uint32_t)strtoul(s, NULL, 16);
}

int pc_gpu_discover(const pc_paths *p, pc_gpu *out, int max)
{
    char pcidir[PC_PATH_MAX];
    if (pc_join(pcidir, sizeof(pcidir), p->sysfs_root, "bus/pci/devices") != 0) {
        return 0;
    }
    char names[128][PC_DIRENT_MAX];
    int n = list_matching(pcidir, NULL, names, 128);
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        char dir[PC_PATH_MAX];
        if (pc_join(dir, sizeof(dir), pcidir, names[i]) != 0) { continue; }
        char cls[64] = "";
        char vendor_s[64] = "";
        if (!read_into(dir, "class", cls, sizeof(cls))) {
            continue;
        }
        if (!read_into(dir, "vendor", vendor_s, sizeof(vendor_s))) {
            continue;
        }
        uint32_t klass = parse_hex32(cls);
        uint32_t vendor = parse_hex32(vendor_s);
        if ((klass >> 16) != 0x03u) {
            continue;
        }
        if (vendor != PC_GPU_VENDOR_NVIDIA && vendor != PC_GPU_VENDOR_AMD) {
            continue;
        }
        pc_gpu *g = &out[count++];
        memset(g, 0, sizeof(*g));
        pc_copy(g->addr, sizeof(g->addr), names[i]);
        g->vendor = vendor;
        g->present = true;
        char status_path[PC_PATH_MAX];
        if (pc_join(status_path, sizeof(status_path), dir, "power/runtime_status") == 0) {
            read_into(dir, "power/runtime_status", g->runtime_status, sizeof(g->runtime_status));
        }
    }
    return count;
}

pc_gpu_power_state pc_gpu_d3cold_state(const pc_paths *p, const pc_gpu *g)
{
    char dir[PC_PATH_MAX];
    char pcidir[PC_PATH_MAX];
    if (pc_join(pcidir, sizeof(pcidir), p->sysfs_root, "bus/pci/devices") != 0) {
        return PC_GPU_POWER_UNAVAILABLE;
    }
    if (pc_join(dir, sizeof(dir), pcidir, g->addr) != 0) {
        return PC_GPU_POWER_UNAVAILABLE;
    }
    char status[64] = "";
    if (!read_into(dir, "power/runtime_status", status, sizeof(status))) {
        return PC_GPU_POWER_UNAVAILABLE;
    }
    if (strcmp(status, "active") == 0) {
        return PC_GPU_POWER_OK;
    }
    char pstate[64] = "";
    if (read_into(dir, "power/state", pstate, sizeof(pstate)) &&
        strcmp(pstate, "D3cold") == 0) {
        return PC_GPU_POWER_D3COLD;
    }
    return PC_GPU_POWER_UNAVAILABLE;
}

bool pc_gpu_filter_power(double watts, double *out)
{
    if (!(watts >= 0.0) || watts > PC_GPU_SPIKE_MAX_W) {
        return false;
    }
    *out = watts;
    return true;
}

pc_gpu_power_state pc_gpu_read_power(const pc_paths *p, const pc_gpu *g, double *watts)
{
    pc_gpu_power_state st = pc_gpu_d3cold_state(p, g);
    if (st != PC_GPU_POWER_OK) {
        return st;
    }
    char dir[PC_PATH_MAX];
    char pcidir[PC_PATH_MAX];
    if (pc_join(pcidir, sizeof(pcidir), p->sysfs_root, "bus/pci/devices") != 0) {
        return PC_GPU_POWER_UNAVAILABLE;
    }
    if (pc_join(dir, sizeof(dir), pcidir, g->addr) != 0) {
        return PC_GPU_POWER_UNAVAILABLE;
    }
    char hwmon[PC_PATH_MAX];
    if (pc_join(hwmon, sizeof(hwmon), dir, "hwmon") != 0) {
        return PC_GPU_POWER_UNAVAILABLE;
    }
    char names[16][PC_DIRENT_MAX];
    int n = list_matching(hwmon, "hwmon", names, 16);
    for (int i = 0; i < n; i++) {
        char hdir[PC_PATH_MAX];
        if (pc_join(hdir, sizeof(hdir), hwmon, names[i]) != 0) { continue; }
        const char *files[] = {"power1_average", "power1_input", NULL};
        for (int f = 0; files[f] != NULL; f++) {
            int64_t uw = 0;
            if (read_i64_into(hdir, files[f], &uw) && uw > 0) {
                double w = (double)uw / 1000000.0;
                double filtered = 0.0;
                if (pc_gpu_filter_power(w, &filtered)) {
                    *watts = filtered;
                    return PC_GPU_POWER_OK;
                }
                return PC_GPU_POWER_UNAVAILABLE;
            }
        }
    }
    return PC_GPU_POWER_UNAVAILABLE;
}
