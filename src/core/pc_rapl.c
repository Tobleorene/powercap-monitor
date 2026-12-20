#define _GNU_SOURCE

#include "pc_core.h"

#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int constraint_index_for(const char *dir, const char *want, bool *names_present,
                                bool *unique)
{
    char name_file[PC_PATH_MAX + 32];
    char suffix[40];
    char name[128];
    bool any = false;
    int matches = 0;
    int found = -1;
    for (int i = 0; i < 8; i++) {
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_name", i) < 0 ||
            pc_join(name_file, sizeof(name_file), dir, suffix) != 0) {
            continue;
        }
        if (pc_read_text(name_file, name, sizeof(name))) {
            any = true;
            if (strcmp(name, want) == 0) {
                matches++;
                found = i;
            }
        }
    }
    if (names_present != NULL) {
        *names_present = any;
    }
    if (unique != NULL) {
        *unique = matches == 1;
    }
    return matches == 1 ? found : -1;
}

static bool read_constraint(const char *dir, int idx, const char *file, int64_t *out)
{
    char path[PC_PATH_MAX];
    char fname[128];
    if (snprintf(fname, sizeof(fname), "constraint_%d_%.32s", idx, file) < 0) {
        return false;
    }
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
    if (snprintf(fname, sizeof(fname), "constraint_%d_%.32s", idx, file) < 0) {
        return false;
    }
    snprintf(val, sizeof(val), "%lld", (long long)value);
    if (pc_join(path, sizeof(path), dir, fname) != 0) {
        return false;
    }
    return pc_write_text(path, val);
}

static void classify_backend(pc_rapl_zone *z, const char *entry)
{
    if (strstr(entry, "mmio") != NULL) {
        pc_copy(z->backend, sizeof(z->backend), "MMIO");
    } else if (strncmp(entry, "intel-rapl", 10) == 0) {
        pc_copy(z->backend, sizeof(z->backend), "MSR");
    } else {
        pc_copy(z->backend, sizeof(z->backend), "generic");
    }
}

bool pc_rapl_refresh(const pc_paths *p, pc_rapl_zone *z)
{
    (void)p;
    if (z == NULL || !z->present) {
        return false;
    }
    bool names = false;
    bool ulong = false;
    bool ushort = false;
    z->idx_long = constraint_index_for(z->dir, "long_term", &names, &ulong);
    z->idx_short = constraint_index_for(z->dir, "short_term", NULL, &ushort);
    z->idx_peak = constraint_index_for(z->dir, "peak_power", NULL, NULL);
    z->names_ok = names && ulong && ushort;
    if (!names) {
        char probe[PC_PATH_MAX + 64];
        if (z->idx_long < 0 &&
            pc_join(probe, sizeof(probe), z->dir, "constraint_0_power_limit_uw") == 0 &&
            pc_path_exists(probe)) {
            z->idx_long = 0;
        }
        if (z->idx_short < 0 &&
            pc_join(probe, sizeof(probe), z->dir, "constraint_1_power_limit_uw") == 0 &&
            pc_path_exists(probe)) {
            z->idx_short = 1;
        }
        if (z->idx_peak < 0 &&
            pc_join(probe, sizeof(probe), z->dir, "constraint_2_power_limit_uw") == 0 &&
            pc_path_exists(probe)) {
            z->idx_peak = 2;
        }
    }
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
        if (read_constraint(z->dir, z->idx_short, "max_power_uw", &v)) {
            z->c1_max_power_uw = v;
        }
    }
    if (z->idx_peak >= 0) {
        int64_t v = 0;
        if (read_constraint(z->dir, z->idx_peak, "power_limit_uw", &v)) {
            z->pl4_uw = v;
        }
    }
    {
        char path[PC_PATH_MAX];
        if (pc_join(path, sizeof(path), z->dir, "constraint_0_max_power_uw") == 0) {
            int64_t v = 0;
            if (pc_read_i64(path, &v)) {
                z->c0_max_power_uw = v;
            }
        }
    }
    {
        char path[PC_PATH_MAX];
        uint64_t uv = 0;
        bool ok_e = false;
        bool ok_r = false;
        if (pc_join(path, sizeof(path), z->dir, "energy_uj") == 0 && pc_read_u64(path, &uv)) {
            z->energy_uj = uv;
            ok_e = true;
        }
        if (pc_join(path, sizeof(path), z->dir, "max_energy_range_uj") == 0 && pc_read_u64(path, &uv)) {
            z->max_energy_range_uj = uv;
            ok_r = true;
        }
        z->has_energy = ok_e && ok_r;
    }
    char probe[PC_PATH_MAX + 64];
    int widx = -1;
    if (z->idx_long >= 0) {
        widx = z->idx_long;
    } else if (z->idx_short >= 0) {
        widx = z->idx_short;
    }
    if (widx >= 0) {
        char suffix[48];
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_power_limit_uw", widx) < 0 ||
            pc_join(probe, sizeof(probe), z->dir, suffix) != 0) {
            return false;
        }
    } else if (pc_join(probe, sizeof(probe), z->dir, "energy_uj") != 0) {
        return false;
    }
    z->writable = access(probe, W_OK) == 0;
    z->w_long = false;
    z->w_short = false;
    if (z->idx_long >= 0) {
        char suffix[48];
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_power_limit_uw", z->idx_long) >= 0 &&
            pc_join(probe, sizeof(probe), z->dir, suffix) == 0) {
            z->w_long = access(probe, W_OK) == 0;
        }
    }
    if (z->idx_short >= 0) {
        char suffix[48];
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_power_limit_uw", z->idx_short) >= 0 &&
            pc_join(probe, sizeof(probe), z->dir, suffix) == 0) {
            z->w_short = access(probe, W_OK) == 0;
        }
    }
    return true;
}

int pc_rapl_scan(const pc_paths *p, pc_rapl_system *sys)
{
    if (sys == NULL) {
        return 0;
    }
    memset(sys, 0, sizeof(*sys));
    sys->energy_idx = -1;
    char powercap[PC_PATH_MAX];
    if (pc_join(powercap, sizeof(powercap), p->sysfs_root, "class/powercap") != 0) {
        return 0;
    }
    DIR *d = opendir(powercap);
    if (d == NULL) {
        return 0;
    }
    int best_score = -1;
    const struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "intel-rapl", 10) != 0) {
            continue;
        }
        if (sys->count >= PC_RAPL_MAX_ZONES) {
            break;
        }
        char dir[PC_PATH_MAX];
        if (pc_join(dir, sizeof(dir), powercap, de->d_name) != 0) {
            continue;
        }
        char name[PC_NAME_MAX] = "";
        char name_file[PC_PATH_MAX];
        if (pc_join(name_file, sizeof(name_file), dir, "name") != 0) {
            continue;
        }
        pc_read_text(name_file, name, sizeof(name));
        if (strncmp(name, "package", 7) != 0) {
            continue;
        }
        pc_rapl_zone *z = &sys->zones[sys->count];
        memset(z, 0, sizeof(*z));
        pc_copy(z->dir, sizeof(z->dir), dir);
        pc_copy(z->name, sizeof(z->name), name);
        z->present = true;
        classify_backend(z, de->d_name);
        pc_rapl_refresh(p, z);
        z->is_control = z->names_ok && z->idx_long >= 0 && z->idx_short >= 0 &&
                        z->w_long && z->w_short;
        int score = 0;
        if (z->has_energy) {
            score = strcmp(z->backend, "MSR") == 0 ? 2 : 1;
        }
        if (score > best_score) {
            best_score = score;
            sys->energy_idx = sys->count;
        }
        sys->count++;
    }
    closedir(d);
    return sys->count;
}

bool pc_rapl_find_package(const pc_paths *p, pc_rapl_zone *z)
{
    pc_rapl_system sys;
    if (pc_rapl_scan(p, &sys) <= 0) {
        return false;
    }
    int idx = sys.energy_idx >= 0 ? sys.energy_idx : 0;
    *z = sys.zones[idx];
    return true;
}

static bool sane_max(int64_t v)
{
    return v > 0 && v <= PC_MAX_SANE_POWER_UW;
}

bool pc_rapl_bounds(const pc_rapl_zone *z, int64_t *min_uw, int64_t *max_uw)
{
    if (z == NULL || min_uw == NULL || max_uw == NULL) {
        return false;
    }
    /* Upper bound: max of all sane candidates (never just constraint_0_max_power_uw,
     * which on H-series laptops reports the 45 W base TDP, not the turbo ceiling).
     * Bounded by stock PL4 when known; 150 W fallback when nothing is sane. */
    const int64_t cands[] = {
        z->max_power_uw, z->c0_max_power_uw, z->c1_max_power_uw,
        z->stock_pl1_uw, z->stock_pl2_uw
    };
    int64_t max = -1;
    for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        if (sane_max(cands[i]) && cands[i] > max) {
            max = cands[i];
        }
    }
    if (max < 0) {
        return false;
    }
    if (sane_max(z->pl4_uw) && z->pl4_uw < max) {
        max = z->pl4_uw;
    }
    int64_t min = -1;
    if (z->min_power_uw > 0 && z->min_power_uw < max) {
        min = z->min_power_uw;
    }
    if (min < 0) {
        min = (int64_t)(PC_FALLBACK_MIN_W * 1000000.0);
    }
    if (min >= max) {
        min = max / 2;
    }
    *min_uw = min;
    *max_uw = max;
    return true;
}

bool pc_rapl_system_bounds(const pc_rapl_system *sys, int64_t *min_uw, int64_t *max_uw)
{
    if (sys == NULL || min_uw == NULL || max_uw == NULL) {
        return false;
    }
    int64_t gmin = 0;
    int64_t gmax = 0;
    bool have = false;
    for (int i = 0; i < sys->count; i++) {
        const pc_rapl_zone *z = &sys->zones[i];
        if (!z->names_ok || z->idx_long < 0 || z->idx_short < 0) {
            continue;
        }
        int64_t mn = 0;
        int64_t mx = 0;
        if (!pc_rapl_bounds(z, &mn, &mx)) {
            return false;
        }
        if (!have) {
            gmin = mn;
            gmax = mx;
            have = true;
        } else {
            if (mn > gmin) {
                gmin = mn;
            }
            if (mx < gmax) {
                gmax = mx;
            }
        }
    }
    if (!have || gmin > gmax) {
        return false;
    }
    *min_uw = gmin;
    *max_uw = gmax;
    return true;
}

double pc_rapl_max_watts(const pc_rapl_zone *z)
{
    int64_t mn = 0;
    int64_t mx = 0;
    if (!pc_rapl_bounds(z, &mn, &mx)) {
        return 0.0;
    }
    return (double)mx / 1000000.0;
}

double pc_rapl_min_watts(const pc_rapl_zone *z)
{
    int64_t mn = 0;
    int64_t mx = 0;
    if (!pc_rapl_bounds(z, &mn, &mx)) {
        return 0.0;
    }
    return (double)mn / 1000000.0;
}

bool pc_rapl_capture_stock_pl4(const pc_paths *p, pc_rapl_zone *z, int64_t *orig_pl4_uw)
{
    if (z == NULL || orig_pl4_uw == NULL) {
        return false;
    }
    if (!z->present) {
        if (!pc_rapl_find_package(p, z)) {
            return false;
        }
    } else if (!pc_rapl_refresh(p, z)) {
        return false;
    }
    if (z->idx_peak < 0) {
        return false;
    }
    *orig_pl4_uw = z->pl4_uw;
    return *orig_pl4_uw > 0;
}

bool pc_rapl_apply_cap(const pc_paths *p, pc_rapl_system *sys, double watts, int64_t *applied_uw)
{
    (void)p;
    if (sys == NULL || sys->count <= 0) {
        return false;
    }
    if (!isfinite(watts) || watts <= 0.0 || watts > 1000000.0) {
        return false;
    }
    int64_t target = (int64_t)(watts * 1000000.0);
    if (target <= 0) {
        return false;
    }
    if (applied_uw != NULL) {
        *applied_uw = target;
    }
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!z->names_ok || z->idx_long < 0 || z->idx_short < 0) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            continue;
        }
        char probe[PC_PATH_MAX + 64];
        char suffix[48];
        bool wl = false;
        bool ws = false;
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_power_limit_uw", z->idx_long) >= 0 &&
            pc_join(probe, sizeof(probe), z->dir, suffix) == 0) {
            wl = access(probe, W_OK) == 0;
        }
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_power_limit_uw", z->idx_short) >= 0 &&
            pc_join(probe, sizeof(probe), z->dir, suffix) == 0) {
            ws = access(probe, W_OK) == 0;
        }
        if (!wl || !ws) {
            z->w_long = wl;
            z->w_short = ws;
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            return false;
        }
        z->w_long = wl;
        z->w_short = ws;
    }
    int64_t gmin = 0;
    int64_t gmax = 0;
    if (!pc_rapl_system_bounds(sys, &gmin, &gmax)) {
        return false;
    }
    int64_t clamped = pc_clamp_i64(target, gmin, gmax);
    bool any_applied = false;
    bool any_required_failed = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!z->names_ok || z->idx_long < 0 || z->idx_short < 0) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            continue;
        }
        if (!z->w_long) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            any_required_failed = true;
            continue;
        }
        int64_t v = clamped;
        bool w1 = write_constraint(z->dir, z->idx_long, "power_limit_uw", v);
        bool w2 = write_constraint(z->dir, z->idx_short, "power_limit_uw", v);
        int64_t r1 = 0;
        int64_t r2 = 0;
        bool ok1 = read_constraint(z->dir, z->idx_long, "power_limit_uw", &r1);
        bool ok2 = read_constraint(z->dir, z->idx_short, "power_limit_uw", &r2);
        bool mismatch = !(w1 && w2 && ok1 && ok2) ||
                        (ok1 && llabs(r1 - v) > PC_READBACK_TOLERANCE_UW) ||
                        (ok2 && llabs(r2 - v) > PC_READBACK_TOLERANCE_UW);
        if (ok1) {
            z->pl1_uw = r1;
        }
        if (ok2) {
            z->pl2_uw = r2;
        }
        if (!z->w_short) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            any_required_failed = true;
        } else if (mismatch) {
            z->verify = PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE;
            any_required_failed = true;
        } else {
            z->verify = PC_RAPL_VERIFY_APPLIED;
            any_applied = true;
        }
    }
    if (applied_uw != NULL) {
        *applied_uw = clamped;
    }
    return any_applied && !any_required_failed;
}

bool pc_rapl_enforce_ceiling(const pc_paths *p, pc_rapl_system *sys, int64_t ceiling_uw,
                             int64_t *applied_uw, int *preserved)
{
    if (p == NULL || sys == NULL || sys->count <= 0 || ceiling_uw <= 0) {
        return false;
    }
    if (preserved != NULL) {
        *preserved = 0;
    }
    if (applied_uw != NULL) {
        *applied_uw = ceiling_uw;
    }
    int64_t gmin = 0;
    int64_t gmax = 0;
    if (!pc_rapl_system_bounds(sys, &gmin, &gmax)) {
        return false;
    }
    int64_t clamped = pc_clamp_i64(ceiling_uw, gmin, gmax);
    bool any_applied = false;
    bool any_failed = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!z->names_ok || z->idx_long < 0 || z->idx_short < 0) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            continue;
        }
        (void)pc_rapl_refresh(p, z);
        if (!z->w_long) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            any_failed = true;
            continue;
        }
        int64_t mn = 0;
        int64_t mx = 0;
        (void)pc_rapl_bounds(z, &mn, &mx);
        int64_t v = pc_clamp_i64(clamped, mn, mx);
        bool was_preserved = false;
        if (z->pl1_uw > 0 && z->pl1_uw < v - PC_READBACK_TOLERANCE_UW) {
            v = z->pl1_uw;
            was_preserved = true;
            if (preserved != NULL) {
                (*preserved)++;
            }
        }
        bool w1 = write_constraint(z->dir, z->idx_long, "power_limit_uw", v);
        bool w2 = write_constraint(z->dir, z->idx_short, "power_limit_uw", v);
        int64_t r1 = 0;
        int64_t r2 = 0;
        bool ok1 = read_constraint(z->dir, z->idx_long, "power_limit_uw", &r1);
        bool ok2 = read_constraint(z->dir, z->idx_short, "power_limit_uw", &r2);
        bool mismatch = !(w1 && w2 && ok1 && ok2) ||
                        (ok1 && llabs(r1 - v) > PC_READBACK_TOLERANCE_UW) ||
                        (ok2 && llabs(r2 - v) > PC_READBACK_TOLERANCE_UW);
        if (ok1) {
            z->pl1_uw = r1;
        }
        if (ok2) {
            z->pl2_uw = r2;
        }
        if (!z->w_short) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            any_failed = true;
        } else if (was_preserved && !mismatch) {
            z->verify = PC_RAPL_VERIFY_EXTERNAL_LIMIT;
            any_applied = true;
        } else if (mismatch) {
            z->verify = PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE;
            any_failed = true;
        } else {
            z->verify = PC_RAPL_VERIFY_APPLIED;
            any_applied = true;
        }
    }
    return any_applied && !any_failed;
}

bool pc_rapl_restore_stock(const pc_paths *p, pc_rapl_system *sys, int64_t pl1_uw, int64_t pl2_uw)
{
    (void)p;
    if (sys == NULL || sys->count <= 0 || pl1_uw <= 0 || pl2_uw <= 0) {
        return false;
    }
    bool any_applied = false;
    bool any_failed = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!z->names_ok || z->idx_long < 0 || z->idx_short < 0) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            continue;
        }
        if (!z->w_long || !z->w_short) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            any_failed = true;
            continue;
        }
        int64_t mn = 0;
        int64_t mx = 0;
        if (!pc_rapl_bounds(z, &mn, &mx)) {
            return false;
        }
        int64_t s1 = z->stock_pl1_uw > 0 ? z->stock_pl1_uw : pl1_uw;
        int64_t s2 = z->stock_pl2_uw > 0 ? z->stock_pl2_uw : pl2_uw;
        int64_t v1 = pc_clamp_i64(s1, mn, mx);
        int64_t v2 = pc_clamp_i64(s2, mn, mx);
        bool w1 = write_constraint(z->dir, z->idx_long, "power_limit_uw", v1);
        bool w2 = write_constraint(z->dir, z->idx_short, "power_limit_uw", v2);
        int64_t r1 = 0;
        int64_t r2 = 0;
        bool ok1 = read_constraint(z->dir, z->idx_long, "power_limit_uw", &r1);
        bool ok2 = read_constraint(z->dir, z->idx_short, "power_limit_uw", &r2);
        bool mismatch = !(w1 && w2 && ok1 && ok2) ||
                        (ok1 && llabs(r1 - v1) > PC_READBACK_TOLERANCE_UW) ||
                        (ok2 && llabs(r2 - v2) > PC_READBACK_TOLERANCE_UW);
        if (ok1) {
            z->pl1_uw = r1;
        }
        if (ok2) {
            z->pl2_uw = r2;
        }
        z->verify = mismatch ? PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE : PC_RAPL_VERIFY_APPLIED;
        if (mismatch) {
            any_failed = true;
        } else {
            any_applied = true;
        }
    }
    return any_applied && !any_failed;
}

bool pc_rapl_check_drift(const pc_paths *p, pc_rapl_system *sys, int64_t expected_uw)
{
    if (sys == NULL) {
        return false;
    }
    bool drift = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (z->idx_long < 0 && z->idx_short < 0) {
            continue;
        }
        pc_rapl_refresh(p, z);
        z->is_control = z->names_ok && z->idx_long >= 0 && z->idx_short >= 0 &&
                        z->w_long && z->w_short;
        if (z->idx_long >= 0 && z->pl1_uw > 0 &&
            llabs(z->pl1_uw - expected_uw) > PC_READBACK_TOLERANCE_UW) {
            z->verify = PC_RAPL_VERIFY_DRIFT_DETECTED;
            drift = true;
        } else if (z->idx_short >= 0 && z->pl2_uw > 0 &&
                   llabs(z->pl2_uw - expected_uw) > PC_READBACK_TOLERANCE_UW) {
            z->verify = PC_RAPL_VERIFY_DRIFT_DETECTED;
            drift = true;
        }
    }
    return drift;
}

const char *pc_rapl_verify_str(pc_rapl_verify v)
{
    switch (v) {
    case PC_RAPL_VERIFY_APPLIED:
        return "applied";
    case PC_RAPL_VERIFY_EXTERNAL_LIMIT:
        return "external-limit";
    case PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE:
        return "locked-by-firmware";
    case PC_RAPL_VERIFY_READ_ONLY:
        return "read-only";
    case PC_RAPL_VERIFY_DRIFT_DETECTED:
        return "drift-detected";
    case PC_RAPL_VERIFY_NONE:
    default:
        return "none";
    }
}

static void append_bounded(char *buf, size_t bufsz, size_t *len, const char *s)
{
    size_t sl = strlen(s);
    if (*len + 1 >= bufsz) {
        return;
    }
    if (sl > bufsz - 1 - *len) {
        sl = bufsz - 1 - *len;
    }
    memcpy(buf + *len, s, sl);
    *len += sl;
    buf[*len] = '\0';
}

void pc_rapl_backend_summary(const pc_rapl_system *sys, char *buf, size_t bufsz)
{
    if (buf == NULL || bufsz == 0) {
        return;
    }
    buf[0] = '\0';
    if (sys == NULL || sys->count <= 0) {
        pc_copy(buf, bufsz, "No RAPL package zone");
        return;
    }
    bool any_applied = false;
    bool any_lock = false;
    bool any_constraint = false;
    bool any_ctrl = false;
    bool any_energy = false;
    bool msr = false;
    bool mmio = false;
    bool generic = false;
    for (int i = 0; i < sys->count; i++) {
        const pc_rapl_zone *z = &sys->zones[i];
        if (z->idx_long >= 0 || z->idx_short >= 0 || z->idx_peak >= 0) {
            any_constraint = true;
        }
        if (z->has_energy) {
            any_energy = true;
        }
        if (z->verify == PC_RAPL_VERIFY_APPLIED) {
            any_applied = true;
        }
        if (z->verify == PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE ||
            z->verify == PC_RAPL_VERIFY_READ_ONLY) {
            any_lock = true;
        }
        if (z->is_control) {
            any_ctrl = true;
            if (strcmp(z->backend, "MMIO") == 0) {
                mmio = true;
            } else if (strcmp(z->backend, "MSR") == 0) {
                msr = true;
            } else {
                generic = true;
            }
        }
    }
    if (any_applied || (any_ctrl && !any_lock)) {
        size_t len = 0;
        pc_copy(buf, bufsz, "Intel RAPL (");
        len = strlen(buf);
        if (msr) {
            append_bounded(buf, bufsz, &len, "MSR");
        }
        if (mmio) {
            if (msr) {
                append_bounded(buf, bufsz, &len, " + ");
            }
            append_bounded(buf, bufsz, &len, "MMIO");
        }
        if (generic) {
            if (msr || mmio) {
                append_bounded(buf, bufsz, &len, " + ");
            }
            append_bounded(buf, bufsz, &len, "generic");
        }
        if (!msr && !mmio && !generic) {
            append_bounded(buf, bufsz, &len, "MSR");
        }
        append_bounded(buf, bufsz, &len, ")");
    } else if (any_constraint) {
        pc_copy(buf, bufsz, "Firmware-Locked (Read-Only)");
    } else if (any_energy) {
        pc_copy(buf, bufsz, "AMD Telemetry-Only (read-only package energy)");
    } else {
        pc_copy(buf, bufsz, "No RAPL package zone");
    }
}
