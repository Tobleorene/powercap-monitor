#define _GNU_SOURCE

#include "pc_core.h"

#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void append_bounded(char *buf, size_t bufsz, size_t *len, const char *s);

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

static long g_write_count = 0;

long pc_rapl_write_count(void)
{
    return g_write_count;
}

void pc_rapl_write_count_reset(void)
{
    g_write_count = 0;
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
    bool ok = pc_write_text(path, val);
    if (ok) {
        g_write_count++;
    }
    return ok;
}

/* Q3-03: classify the zone's role. A zone with constraint power-limit
 * attributes is control-shaped: it is REQUIRED when names resolve and both
 * attributes are writable, AMBIGUOUS when names cannot be resolved uniquely,
 * UNAVAILABLE when not writable. Only a zone with NO constraint attributes
 * at all is positively TELEMETRY_ONLY. */
static void classify_role(pc_rapl_zone *z)
{
    bool has_ctrl_files = false;
    for (int i = 0; i < 8 && !has_ctrl_files; i++) {
        char suffix[48];
        char probe[PC_PATH_MAX + 64];
        if (snprintf(suffix, sizeof(suffix), "constraint_%d_power_limit_uw", i) >= 0 &&
            pc_join(probe, sizeof(probe), z->dir, suffix) == 0 &&
            pc_path_exists(probe)) {
            has_ctrl_files = true;
        }
    }
    if (!has_ctrl_files) {
        z->role = PC_ZONE_TELEMETRY_ONLY;
    } else if (!z->names_ok || z->idx_long < 0 || z->idx_short < 0) {
        z->role = PC_ZONE_AMBIGUOUS;
    } else if (z->w_long && z->w_short) {
        z->role = PC_ZONE_REQUIRED;
    } else {
        z->role = PC_ZONE_UNAVAILABLE;
    }
    z->is_control = (z->role == PC_ZONE_REQUIRED);
}

bool pc_zone_required(const pc_rapl_zone *z)
{
    return z != NULL && z->present && z->role != PC_ZONE_TELEMETRY_ONLY;
}

int pc_rapl_system_required(const pc_rapl_system *sys)
{
    if (sys == NULL) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < sys->count; i++) {
        if (pc_zone_required(&sys->zones[i])) {
            n++;
        }
    }
    return n;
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
    /* R4-01: invalidate EVERY reading before re-reading. A failed or
     * malformed read must leave the field invalid, never a stale value that
     * write decisions could mistake for a fresh reading. */
    z->pl1_valid = false;
    z->pl2_valid = false;
    z->pl4_valid = false;
    z->pl1_uw = 0;
    z->pl2_uw = 0;
    z->pl4_uw = 0;
    z->pl1_time_us = 0;
    z->pl2_time_us = 0;
    z->min_power_uw = 0;
    z->max_power_uw = 0;
    z->c0_max_power_uw = 0;
    z->c1_max_power_uw = 0;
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
            z->pl1_valid = true;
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
            z->pl2_valid = true;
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
            z->pl4_valid = true;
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
    classify_role(z);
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

/* Q3-04: bounds carry provenance. Ceiling candidates are firmware-advertised
 * maximums (zone max_power_uw, constraint_*_max_power_uw; source FIRMWARE)
 * and persisted observed stock defaults (stock PL1/PL2; source OBSERVED — an
 * observed default is NOT proof of a supported sustained PL1, it is only
 * labelled as such). Current PL readings are never candidates, and PL4 is
 * only a cap, never proof of a supported sustained PL1. Contradictory
 * minimum bounds (min >= max) make the bounds UNKNOWN (refuse) — never
 * substitute max/2. */
bool pc_rapl_bounds_ex(const pc_rapl_zone *z, pc_bounds *b)
{
    if (z == NULL || b == NULL) {
        return false;
    }
    memset(b, 0, sizeof(*b));
    const int64_t fw[] = { z->max_power_uw, z->c0_max_power_uw, z->c1_max_power_uw };
    const int64_t obs[] = { z->stock_pl1_uw, z->stock_pl2_uw };
    int64_t max = -1;
    pc_bounds_src max_src = PC_BOUNDS_UNKNOWN;
    for (size_t i = 0; i < sizeof(fw) / sizeof(fw[0]); i++) {
        if (sane_max(fw[i]) && fw[i] > max) {
            max = fw[i];
            max_src = PC_BOUNDS_FIRMWARE;
        }
    }
    for (size_t i = 0; i < sizeof(obs) / sizeof(obs[0]); i++) {
        if (sane_max(obs[i]) && obs[i] > max) {
            max = obs[i];
            max_src = PC_BOUNDS_OBSERVED;
        }
    }
    if (max < 0) {
        return false;
    }
    if (sane_max(z->pl4_uw) && z->pl4_uw < max) {
        max = z->pl4_uw;
    }
    int64_t min = -1;
    pc_bounds_src min_src = PC_BOUNDS_UNKNOWN;
    if (z->min_power_uw > 0 && sane_max(z->min_power_uw)) {
        min = z->min_power_uw;
        min_src = PC_BOUNDS_FIRMWARE;
    }
    if (min < 0) {
        /* no firmware minimum: conservative floor, explicitly not derived
         * from max (no max/2 heuristic) */
        min = (int64_t)(PC_FALLBACK_MIN_W * 1000000.0);
    }
    if (min >= max) {
        return false;
    }
    b->min_uw = min;
    b->max_uw = max;
    b->min_src = min_src;
    b->max_src = max_src;
    return true;
}

bool pc_rapl_bounds(const pc_rapl_zone *z, int64_t *min_uw, int64_t *max_uw)
{
    pc_bounds b;
    if (!pc_rapl_bounds_ex(z, &b)) {
        return false;
    }
    if (min_uw != NULL) {
        *min_uw = b.min_uw;
    }
    if (max_uw != NULL) {
        *max_uw = b.max_uw;
    }
    return true;
}

bool pc_rapl_system_bounds_ex(const pc_rapl_system *sys, pc_bounds *b)
{
    if (sys == NULL || b == NULL) {
        return false;
    }
    memset(b, 0, sizeof(*b));
    int64_t gmin = 0;
    int64_t gmax = 0;
    bool have = false;
    pc_bounds_src gmin_src = PC_BOUNDS_UNKNOWN;
    pc_bounds_src gmax_src = PC_BOUNDS_UNKNOWN;
    for (int i = 0; i < sys->count; i++) {
        const pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        pc_bounds zb;
        if (!pc_rapl_bounds_ex(z, &zb)) {
            return false;
        }
        if (!have) {
            gmin = zb.min_uw;
            gmax = zb.max_uw;
            gmin_src = zb.min_src;
            gmax_src = zb.max_src;
            have = true;
        } else {
            if (zb.min_uw > gmin) {
                gmin = zb.min_uw;
                gmin_src = zb.min_src;
            }
            if (zb.max_uw < gmax) {
                gmax = zb.max_uw;
                gmax_src = zb.max_src;
            }
        }
    }
    if (!have || gmin > gmax) {
        return false;
    }
    b->min_uw = gmin;
    b->max_uw = gmax;
    b->min_src = gmin_src;
    b->max_src = gmax_src;
    return true;
}

bool pc_rapl_system_bounds(const pc_rapl_system *sys, int64_t *min_uw, int64_t *max_uw)
{
    pc_bounds b;
    if (!pc_rapl_system_bounds_ex(sys, &b)) {
        return false;
    }
    if (min_uw != NULL) {
        *min_uw = b.min_uw;
    }
    if (max_uw != NULL) {
        *max_uw = b.max_uw;
    }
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
    if (z->idx_peak < 0 || !z->pl4_valid) {
        return false;
    }
    *orig_pl4_uw = z->pl4_uw;
    return *orig_pl4_uw > 0;
}

bool pc_rapl_apply_cap_ex(const pc_paths *p, pc_rapl_system *sys, double watts,
                          int64_t *applied_uw, bool *partial)
{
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
        *applied_uw = 0;
    }
    if (partial != NULL) {
        *partial = false;
    }
    /* Q3-03: the required set is every zone that is not positively
     * telemetry-only. Preflight: all required zones must be present,
     * unambiguous and writable BEFORE any write (zero-write guarantee for
     * preflight-detectable failures). */
    bool preflight_failed = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (!pc_path_exists(z->dir)) {
            z->verify = PC_RAPL_VERIFY_UNAVAILABLE;
            preflight_failed = true;
            continue;
        }
        (void)pc_rapl_refresh(p, z);
        if (z->role == PC_ZONE_AMBIGUOUS) {
            z->verify = PC_RAPL_VERIFY_AMBIGUOUS;
            preflight_failed = true;
            continue;
        }
        if (z->role == PC_ZONE_UNAVAILABLE || !z->w_long || !z->w_short) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            preflight_failed = true;
            continue;
        }
    }
    if (preflight_failed || pc_rapl_system_required(sys) <= 0) {
        return false;
    }
    pc_bounds gb;
    if (!pc_rapl_system_bounds_ex(sys, &gb)) {
        return false;
    }
    /* Explicit user request: an absolute target, clamped to the common
     * validated interval. NOTE: an explicit request may raise a previously
     * lower limit; safety of an increase cannot be established from the
     * request alone — automatic paths never do this (see enforce_ceiling). */
    int64_t clamped = pc_clamp_i64(target, gb.min_uw, gb.max_uw);
    bool any_applied = false;
    bool any_failed = false;
    bool any_write = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (!pc_path_exists(z->dir)) {
            z->verify = PC_RAPL_VERIFY_UNAVAILABLE;
            any_failed = true;
            continue;
        }
        pc_bounds zb;
        if (!pc_rapl_bounds_ex(z, &zb)) {
            z->verify = PC_RAPL_VERIFY_NONE;
            any_failed = true;
            continue;
        }
        int64_t v = pc_clamp_i64(clamped, zb.min_uw, zb.max_uw);
        bool w1 = write_constraint(z->dir, z->idx_long, "power_limit_uw", v);
        bool w2 = write_constraint(z->dir, z->idx_short, "power_limit_uw", v);
        any_write = any_write || w1 || w2;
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
        if (mismatch) {
            z->verify = PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE;
            any_failed = true;
        } else {
            z->verify = PC_RAPL_VERIFY_APPLIED;
            any_applied = true;
        }
    }
    if (applied_uw != NULL) {
        *applied_uw = any_applied ? clamped : 0;
    }
    if (partial != NULL) {
        *partial = any_write && !(any_applied && !any_failed);
    }
    return any_applied && !any_failed;
}

bool pc_rapl_apply_cap(const pc_paths *p, pc_rapl_system *sys, double watts, int64_t *applied_uw)
{
    return pc_rapl_apply_cap_ex(p, sys, watts, applied_uw, NULL);
}

bool pc_rapl_enforce_ceiling_ex(const pc_paths *p, pc_rapl_system *sys, int64_t ceiling_uw,
                                int64_t *applied_uw, int *preserved, bool *partial)
{
    if (p == NULL || sys == NULL || sys->count <= 0 || ceiling_uw <= 0) {
        return false;
    }
    if (preserved != NULL) {
        *preserved = 0;
    }
    if (applied_uw != NULL) {
        *applied_uw = 0;
    }
    if (partial != NULL) {
        *partial = false;
    }
    if (pc_rapl_system_required(sys) <= 0) {
        return false;
    }
    pc_bounds gb;
    if (!pc_rapl_system_bounds_ex(sys, &gb)) {
        return false;
    }
    /* Q3-01: a ceiling below the supported minimum cannot be enforced without
     * raising the ceiling — report inability instead of clamping upward. */
    if (ceiling_uw < gb.min_uw) {
        return false;
    }
    int64_t clamped = pc_clamp_i64(ceiling_uw, gb.min_uw, gb.max_uw);
    bool any_ok = false;
    bool any_failed = false;
    bool any_write = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (!pc_path_exists(z->dir)) {
            z->verify = PC_RAPL_VERIFY_UNAVAILABLE;
            any_failed = true;
            continue;
        }
        (void)pc_rapl_refresh(p, z);
        if (z->role == PC_ZONE_AMBIGUOUS) {
            z->verify = PC_RAPL_VERIFY_AMBIGUOUS;
            any_failed = true;
            continue;
        }
        if (z->role == PC_ZONE_UNAVAILABLE || !z->w_long || !z->w_short) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            any_failed = true;
            continue;
        }
        /* R4-01: refuse uncertain/unreadable current values (validity flags,
         * not stale magnitudes): never write on top of an unknown state in an
         * automatic path */
        if (!z->pl1_valid || !z->pl2_valid) {
            z->verify = PC_RAPL_VERIFY_NONE;
            any_failed = true;
            continue;
        }
        pc_bounds zb;
        if (!pc_rapl_bounds_ex(z, &zb)) {
            z->verify = PC_RAPL_VERIFY_NONE;
            any_failed = true;
            continue;
        }
        int64_t v = pc_clamp_i64(clamped, zb.min_uw, zb.max_uw);
        bool zone_external = false;
        bool mismatch = false;
        /* each constraint attribute independently: lower valid limit ->
         * preserve (no write); above ceiling -> lower it (write); within
         * tolerance -> already compliant (no write) */
        const int idxs[2] = { z->idx_long, z->idx_short };
        const int64_t cur[2] = { z->pl1_uw, z->pl2_uw };
        for (int a = 0; a < 2; a++) {
            if (idxs[a] < 0) {
                continue;
            }
            if (cur[a] < v - PC_READBACK_TOLERANCE_UW) {
                zone_external = true;
                continue;
            }
            if (cur[a] > v + PC_READBACK_TOLERANCE_UW) {
                bool w = write_constraint(z->dir, idxs[a], "power_limit_uw", v);
                any_write = any_write || w;
                int64_t r = 0;
                bool ok = read_constraint(z->dir, idxs[a], "power_limit_uw", &r);
                if (ok) {
                    if (a == 0) {
                        z->pl1_uw = r;
                    } else {
                        z->pl2_uw = r;
                    }
                }
                mismatch = mismatch || !w || !ok || llabs(r - v) > PC_READBACK_TOLERANCE_UW;
            }
        }
        if (mismatch) {
            z->verify = PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE;
            any_failed = true;
        } else if (zone_external) {
            z->verify = PC_RAPL_VERIFY_EXTERNAL_LIMIT;
            any_ok = true;
            if (preserved != NULL) {
                (*preserved)++;
            }
        } else {
            z->verify = PC_RAPL_VERIFY_APPLIED;
            any_ok = true;
        }
    }
    if (applied_uw != NULL) {
        *applied_uw = any_ok ? clamped : 0;
    }
    if (partial != NULL) {
        *partial = any_write && !(any_ok && !any_failed);
    }
    return any_ok && !any_failed;
}

bool pc_rapl_enforce_ceiling(const pc_paths *p, pc_rapl_system *sys, int64_t ceiling_uw,
                             int64_t *applied_uw, int *preserved)
{
    return pc_rapl_enforce_ceiling_ex(p, sys, ceiling_uw, applied_uw, preserved, NULL);
}

/* R4-04: RestoreStock uses the same complete required-set preflight as
 * SetLimit — every required zone must be present, unambiguous, writable,
 * bounds-known and have a matched stock snapshot BEFORE any write. A global
 * fallback (pl1_uw/pl2_uw) is only used for zones without their own snapshot
 * (legacy state files); with per-zone persistence the daemon passes 0 and an
 * unmatched zone refuses. Sequential writes are not atomic: *partial is set
 * when writes happened without a clean full result. */
bool pc_rapl_restore_stock_ex(const pc_paths *p, pc_rapl_system *sys, int64_t pl1_uw,
                              int64_t pl2_uw, bool *partial)
{
    if (sys == NULL || sys->count <= 0) {
        return false;
    }
    if (partial != NULL) {
        *partial = false;
    }
    if (pc_rapl_system_required(sys) <= 0) {
        return false;
    }
    bool preflight_failed = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (!pc_path_exists(z->dir)) {
            z->verify = PC_RAPL_VERIFY_UNAVAILABLE;
            preflight_failed = true;
            continue;
        }
        (void)pc_rapl_refresh(p, z);
        if (z->role == PC_ZONE_AMBIGUOUS) {
            z->verify = PC_RAPL_VERIFY_AMBIGUOUS;
            preflight_failed = true;
            continue;
        }
        if (z->role == PC_ZONE_UNAVAILABLE || !z->w_long || !z->w_short) {
            z->verify = PC_RAPL_VERIFY_READ_ONLY;
            preflight_failed = true;
            continue;
        }
        pc_bounds zb;
        if (!pc_rapl_bounds_ex(z, &zb)) {
            z->verify = PC_RAPL_VERIFY_NONE;
            preflight_failed = true;
            continue;
        }
        int64_t s1 = z->stock_pl1_uw > 0 ? z->stock_pl1_uw : pl1_uw;
        int64_t s2 = z->stock_pl2_uw > 0 ? z->stock_pl2_uw : pl2_uw;
        if (s1 <= 0 || s2 <= 0) {
            z->verify = PC_RAPL_VERIFY_NONE;
            preflight_failed = true;
            continue;
        }
    }
    if (preflight_failed) {
        return false;
    }
    bool any_applied = false;
    bool any_failed = false;
    bool any_write = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (!pc_path_exists(z->dir)) {
            z->verify = PC_RAPL_VERIFY_UNAVAILABLE;
            any_failed = true;
            continue;
        }
        pc_bounds zb;
        if (!pc_rapl_bounds_ex(z, &zb)) {
            z->verify = PC_RAPL_VERIFY_NONE;
            any_failed = true;
            continue;
        }
        int64_t s1 = z->stock_pl1_uw > 0 ? z->stock_pl1_uw : pl1_uw;
        int64_t s2 = z->stock_pl2_uw > 0 ? z->stock_pl2_uw : pl2_uw;
        int64_t v1 = pc_clamp_i64(s1, zb.min_uw, zb.max_uw);
        int64_t v2 = pc_clamp_i64(s2, zb.min_uw, zb.max_uw);
        bool w1 = write_constraint(z->dir, z->idx_long, "power_limit_uw", v1);
        bool w2 = write_constraint(z->dir, z->idx_short, "power_limit_uw", v2);
        any_write = any_write || w1 || w2;
        int64_t r1 = 0;
        int64_t r2 = 0;
        bool ok1 = read_constraint(z->dir, z->idx_long, "power_limit_uw", &r1);
        bool ok2 = read_constraint(z->dir, z->idx_short, "power_limit_uw", &r2);
        bool mismatch = !(w1 && w2 && ok1 && ok2) ||
                        (ok1 && llabs(r1 - v1) > PC_READBACK_TOLERANCE_UW) ||
                        (ok2 && llabs(r2 - v2) > PC_READBACK_TOLERANCE_UW);
        if (ok1) {
            z->pl1_uw = r1;
            z->pl1_valid = true;
        }
        if (ok2) {
            z->pl2_uw = r2;
            z->pl2_valid = true;
        }
        z->verify = mismatch ? PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE : PC_RAPL_VERIFY_APPLIED;
        if (mismatch) {
            any_failed = true;
        } else {
            any_applied = true;
        }
    }
    if (partial != NULL) {
        *partial = any_write && !(any_applied && !any_failed);
    }
    return any_applied && !any_failed;
}

bool pc_rapl_restore_stock(const pc_paths *p, pc_rapl_system *sys, int64_t pl1_uw, int64_t pl2_uw)
{
    return pc_rapl_restore_stock_ex(p, sys, pl1_uw, pl2_uw, NULL);
}

/* Q3-01: drift means a required zone's limit was RAISED above the enforced
 * ceiling (firmware/EC raised the protection). A persistent LOWER external
 * limit is compliant, not drift, and must not trigger repeated writes. Both
 * constraints are checked. A disappeared required zone counts as drift so
 * the watchdog re-applies. */
bool pc_rapl_check_drift(const pc_paths *p, pc_rapl_system *sys, int64_t expected_uw)
{
    if (sys == NULL) {
        return false;
    }
    bool drift = false;
    for (int i = 0; i < sys->count; i++) {
        pc_rapl_zone *z = &sys->zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (!pc_path_exists(z->dir)) {
            z->verify = PC_RAPL_VERIFY_UNAVAILABLE;
            drift = true;
            continue;
        }
        pc_rapl_refresh(p, z);
        bool bad = false;
        if (z->idx_long >= 0 && z->pl1_valid &&
            z->pl1_uw > expected_uw + PC_READBACK_TOLERANCE_UW) {
            bad = true;
        }
        if (z->idx_short >= 0 && z->pl2_valid &&
            z->pl2_uw > expected_uw + PC_READBACK_TOLERANCE_UW) {
            bad = true;
        }
        if (bad) {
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
    case PC_RAPL_VERIFY_AMBIGUOUS:
        return "ambiguous";
    case PC_RAPL_VERIFY_UNAVAILABLE:
        return "unavailable";
    case PC_RAPL_VERIFY_NONE:
    default:
        return "none";
    }
}

static int verify_rank(pc_rapl_verify v)
{
    switch (v) {
    case PC_RAPL_VERIFY_DRIFT_DETECTED:
        return 5;
    case PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE:
        return 4;
    case PC_RAPL_VERIFY_AMBIGUOUS:
        return 3;
    case PC_RAPL_VERIFY_UNAVAILABLE:
        return 3;
    case PC_RAPL_VERIFY_READ_ONLY:
        return 3;
    case PC_RAPL_VERIFY_EXTERNAL_LIMIT:
        return 2;
    case PC_RAPL_VERIFY_APPLIED:
        return 1;
    case PC_RAPL_VERIFY_NONE:
    default:
        return 0;
    }
}

/* Q3-02: truthful status from a fresh scan. Per required zone, both
 * constraints are re-read; states: unavailable (zone gone or readings
 * invalid), ambiguous, read-only, and — when a cap is active — drift
 * (above ceiling), external-limit (valid lower limit, compliant) or applied
 * (at the ceiling). No stale cached zone is ever reported as current: the
 * caller passes scan_ok=false when the fresh scan failed. */
bool pc_status_compute_inv(const pc_rapl_system *sys, bool scan_ok, int64_t ceiling_uw,
                           int64_t last_applied_uw, const char *const *missing_ids,
                           int n_missing, pc_status *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->scan_ok = scan_ok;
    out->have_limit = ceiling_uw > 0;
    out->ceiling_uw = ceiling_uw > 0 ? ceiling_uw : 0;
    out->last_applied_uw = last_applied_uw;
    if (!scan_ok || sys == NULL || sys->count <= 0) {
        out->worst = PC_RAPL_VERIFY_UNAVAILABLE;
        pc_copy(out->backend, sizeof(out->backend), "No RAPL package zone");
        pc_copy(out->zonestat, sizeof(out->zonestat), "unavailable");
        /* R4-02: even with no scan, known required members stay required */
        if (n_missing > 0 && missing_ids != NULL) {
            size_t zl = strlen(out->zonestat);
            out->required += n_missing;
            for (int m = 0; m < n_missing; m++) {
                if (zl > 0) {
                    append_bounded(out->zonestat, sizeof(out->zonestat), &zl, ",");
                }
                append_bounded(out->zonestat, sizeof(out->zonestat), &zl, missing_ids[m]);
                append_bounded(out->zonestat, sizeof(out->zonestat), &zl, ":unavailable");
            }
            if (out->have_limit) {
                out->partial = out->required > 0 && out->verified < out->required;
            }
        }
        return true;
    }
    out->have_zone = true;
    pc_rapl_backend_summary(sys, out->backend, sizeof(out->backend));
    size_t zl = 0;
    out->zonestat[0] = '\0';
    int worst_rank = 0;
    int64_t eff = 0;
    for (int i = 0; i < sys->count; i++) {
        const pc_rapl_zone *z = &sys->zones[i];
        const char *slash = strrchr(z->dir, '/');
        const char *base = slash != NULL ? slash + 1 : z->dir;
        pc_rapl_verify v;
        bool readable = z->pl1_valid && z->pl2_valid;
        if (!pc_path_exists(z->dir)) {
            v = PC_RAPL_VERIFY_UNAVAILABLE;
        } else if (z->role == PC_ZONE_AMBIGUOUS) {
            v = PC_RAPL_VERIFY_AMBIGUOUS;
        } else if (z->role == PC_ZONE_UNAVAILABLE) {
            v = PC_RAPL_VERIFY_READ_ONLY;
        } else if (z->role == PC_ZONE_TELEMETRY_ONLY) {
            v = PC_RAPL_VERIFY_NONE;
        } else if (!readable) {
            v = PC_RAPL_VERIFY_UNAVAILABLE;
        } else if (!out->have_limit) {
            v = PC_RAPL_VERIFY_NONE;
        } else if (z->pl1_uw > ceiling_uw + PC_READBACK_TOLERANCE_UW ||
                   z->pl2_uw > ceiling_uw + PC_READBACK_TOLERANCE_UW) {
            v = PC_RAPL_VERIFY_DRIFT_DETECTED;
        } else if (z->pl1_uw < ceiling_uw - PC_READBACK_TOLERANCE_UW ||
                   z->pl2_uw < ceiling_uw - PC_READBACK_TOLERANCE_UW) {
            v = PC_RAPL_VERIFY_EXTERNAL_LIMIT;
        } else {
            v = PC_RAPL_VERIFY_APPLIED;
        }
        if (zl > 0) {
            append_bounded(out->zonestat, sizeof(out->zonestat), &zl, ",");
        }
        append_bounded(out->zonestat, sizeof(out->zonestat), &zl, base);
        append_bounded(out->zonestat, sizeof(out->zonestat), &zl, ":");
        append_bounded(out->zonestat, sizeof(out->zonestat), &zl, pc_rapl_verify_str(v));
        if (pc_zone_required(z)) {
            out->required++;
            if (v == PC_RAPL_VERIFY_APPLIED || v == PC_RAPL_VERIFY_EXTERNAL_LIMIT ||
                (!out->have_limit && readable)) {
                out->verified++;
            }
            if (v == PC_RAPL_VERIFY_EXTERNAL_LIMIT) {
                out->external++;
            }
            if (readable && (eff == 0 || z->pl1_uw < eff)) {
                eff = z->pl1_uw;
            }
        }
        int rank = verify_rank(v);
        if (pc_zone_required(z) && rank > worst_rank) {
            worst_rank = rank;
            out->worst = v;
        }
    }
    /* R4-02: known required members missing from this scan stay required */
    for (int m = 0; m < n_missing; m++) {
        if (missing_ids == NULL || missing_ids[m] == NULL) {
            continue;
        }
        out->required++;
        if (zl > 0) {
            append_bounded(out->zonestat, sizeof(out->zonestat), &zl, ",");
        }
        append_bounded(out->zonestat, sizeof(out->zonestat), &zl, missing_ids[m]);
        append_bounded(out->zonestat, sizeof(out->zonestat), &zl, ":unavailable");
        int rank = verify_rank(PC_RAPL_VERIFY_UNAVAILABLE);
        if (rank > worst_rank) {
            worst_rank = rank;
            out->worst = PC_RAPL_VERIFY_UNAVAILABLE;
        }
    }
    out->effective_uw = eff;
    out->partial = out->have_limit && out->required > 0 && out->verified < out->required;
    out->enforcing = out->have_limit && out->required > 0 && out->verified == out->required;
    out->bounds_ok = pc_rapl_system_bounds_ex(sys, &out->bounds);
    if (sys->energy_idx >= 0 && sys->energy_idx < sys->count) {
        const pc_rapl_zone *z = &sys->zones[sys->energy_idx];
        out->pl1_w = (double)z->pl1_uw / 1000000.0;
        out->pl2_w = (double)z->pl2_uw / 1000000.0;
        out->pl4_w = (double)z->pl4_uw / 1000000.0;
    }
    return true;
}

bool pc_status_compute(const pc_rapl_system *sys, bool scan_ok, int64_t ceiling_uw,
                       int64_t last_applied_uw, pc_status *out)
{
    return pc_status_compute_inv(sys, scan_ok, ceiling_uw, last_applied_uw, NULL, 0, out);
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
