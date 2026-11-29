#define _GNU_SOURCE

#include "pc_core.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

static int constraint_index_for(const char *dir, const char *want)
{
    char name_file[PC_PATH_MAX + 32];
    char name[128];
    for (int i = 0; i < 8; i++) {
        if (snprintf(name_file, sizeof(name_file), "%s/constraint_%d_name", dir, i) < 0) {
            continue;
        }
        if (pc_read_text(name_file, name, sizeof(name)) && strcmp(name, want) == 0) {
            return i;
        }
    }
    return -1;
}

static bool read_constraint(const char *dir, int idx, const char *file, int64_t *out)
{
    char path[PC_PATH_MAX];
    char fname[128];
    snprintf(fname, sizeof(fname), "constraint_%d_%s", idx, file);
    if (pc_join(path, sizeof(path), dir, fname) != 0) {
        return false;
    }
    return pc_read_i64(path, out);
}

static bool write_constraint(const char *dir, int idx, const char *file, int64_t value)
{
    char path[PC_PATH_MAX];
    char fname[128];
    char val[32];
    snprintf(fname, sizeof(fname), "constraint_%d_%s", idx, file);
    snprintf(val, sizeof(val), "%lld", (long long)value);
    if (pc_join(path, sizeof(path), dir, fname) != 0) {
        return false;
    }
    return pc_write_text(path, val);
}

bool pc_rapl_find_package(const pc_paths *p, pc_rapl_zone *z)
{
    char powercap[PC_PATH_MAX];
    if (pc_join(powercap, sizeof(powercap), p->sysfs_root, "class/powercap") != 0) {
        return false;
    }
    DIR *d = opendir(powercap);
    if (d == NULL) {
        return false;
    }
    bool found = false;
    const struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "intel-rapl", 10) != 0) {
            continue;
        }
        char dir[PC_PATH_MAX];
        if (pc_join(dir, sizeof(dir), powercap, de->d_name) != 0) { continue; }
        char name[PC_NAME_MAX] = "";
        char name_file[PC_PATH_MAX];
        if (pc_join(name_file, sizeof(name_file), dir, "name") != 0) { continue; }
        pc_read_text(name_file, name, sizeof(name));
        if (strncmp(name, "package", 7) != 0) {
            continue;
        }
        memset(z, 0, sizeof(*z));
        snprintf(z->dir, sizeof(z->dir), "%s", dir);
        snprintf(z->name, sizeof(z->name), "%s", name);
        z->present = true;
        found = true;
        break;
    }
    closedir(d);
    if (found) {
        pc_rapl_refresh(p, z);
    }
    return found;
}

bool pc_rapl_refresh(const pc_paths *p, pc_rapl_zone *z)
{
    (void)p;
    if (!z->present) {
        return false;
    }
    z->idx_long = constraint_index_for(z->dir, "long_term");
    z->idx_short = constraint_index_for(z->dir, "short_term");
    z->idx_peak = constraint_index_for(z->dir, "peak_power");
    if (z->idx_long >= 0) {
        int64_t v = 0;
        if (read_constraint(z->dir, z->idx_long, "power_limit_uw", &v)) {
            z->pl1_uw = v;
        }
        if (read_constraint(z->dir, z->idx_long, "time_window_us", &v)) {
            z->pl1_time_us = v;
        }
        if (read_constraint(z->dir, z->idx_long, "min_power_uw", &v)) {
            z->min_power_uw = v;
        }
        if (read_constraint(z->dir, z->idx_long, "max_power_uw", &v)) {
            z->max_power_uw = v;
        }
    }
    if (z->idx_short >= 0) {
        int64_t v = 0;
        if (read_constraint(z->dir, z->idx_short, "power_limit_uw", &v)) {
            z->pl2_uw = v;
        }
        if (read_constraint(z->dir, z->idx_short, "time_window_us", &v)) {
            z->pl2_time_us = v;
        }
    }
    if (z->idx_peak >= 0) {
        int64_t v = 0;
        if (read_constraint(z->dir, z->idx_peak, "power_limit_uw", &v)) {
            z->pl4_uw = v;
        }
    }
    char path[PC_PATH_MAX];
    uint64_t uv = 0;
    if (pc_join(path, sizeof(path), z->dir, "energy_uj") == 0 && pc_read_u64(path, &uv)) {
        z->energy_uj = uv;
    }
    if (pc_join(path, sizeof(path), z->dir, "max_energy_range_uj") == 0 && pc_read_u64(path, &uv)) {
        z->max_energy_range_uj = uv;
    }
    int fd = open(z->dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
        char probe[PC_PATH_MAX + 64];
        if (z->idx_long >= 0) {
            snprintf(probe, sizeof(probe), "%s/constraint_%d_power_limit_uw", z->dir, z->idx_long);
        } else {
            snprintf(probe, sizeof(probe), "%s/energy_uj", z->dir);
        }
        z->writable = access(probe, W_OK) == 0;
        close(fd);
    }
    return true;
}

double pc_rapl_max_watts(const pc_rapl_zone *z)
{
    return (double)z->max_power_uw / 1000000.0;
}

double pc_rapl_min_watts(const pc_rapl_zone *z)
{
    return (double)z->min_power_uw / 1000000.0;
}

bool pc_rapl_capture_stock_pl4(const pc_paths *p, pc_rapl_zone *z, int64_t *orig_pl4_uw)
{
    if (!pc_rapl_refresh(p, z)) {
        return false;
    }
    if (z->idx_peak < 0) {
        return false;
    }
    *orig_pl4_uw = z->pl4_uw;
    return *orig_pl4_uw > 0;
}

bool pc_rapl_apply_cap(const pc_paths *p, pc_rapl_zone *z, double watts, int64_t *applied_uw)
{
    if (!pc_rapl_refresh(p, z)) {
        return false;
    }
    if (z->idx_long < 0 || z->idx_short < 0) {
        return false;
    }
    int64_t lo = z->min_power_uw > 0 ? z->min_power_uw : 0;
    int64_t hi = z->max_power_uw > 0 ? z->max_power_uw : (int64_t)(watts * 1000000.0);
    int64_t target_uw = (int64_t)(watts * 1000000.0);
    if (target_uw < 0) {
        target_uw = 0;
    }
    int64_t clamped = pc_clamp_i64(target_uw, lo, hi);
    bool ok = write_constraint(z->dir, z->idx_long, "power_limit_uw", clamped);
    ok = write_constraint(z->dir, z->idx_short, "power_limit_uw", clamped) && ok;
    if (applied_uw != NULL) {
        *applied_uw = clamped;
    }
    return ok;
}
