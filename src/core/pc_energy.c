#define _GNU_SOURCE

#include "pc_core.h"

#include <math.h>
#include <string.h>

/* Interval power from a wrapping energy counter.
 * Limitations: a counter reset or more than one wrap inside one interval is
 * indistinguishable from a small delta; both samples must be within the known
 * counter range [0, max_range_uj] when the range is known, and the interval
 * must be finite and positive. */
double pc_energy_power_w(uint64_t prev_uj, uint64_t cur_uj, uint64_t max_range_uj, double dt_s)
{
    if (!isfinite(dt_s) || !(dt_s > 0.0)) {
        return -1.0;
    }
    if (max_range_uj > 0 && (prev_uj > max_range_uj || cur_uj > max_range_uj)) {
        return -1.0;
    }
    uint64_t delta = 0;
    if (cur_uj >= prev_uj) {
        delta = cur_uj - prev_uj;
        if (max_range_uj > 0 && delta > max_range_uj) {
            return -1.0;
        }
    } else if (max_range_uj > 0) {
        delta = (max_range_uj - prev_uj) + cur_uj;
    } else {
        return -1.0;
    }
    return ((double)delta / 1000000.0) / dt_s;
}

/* Q3-05: persistent energy-delta sample. The sample is reset whenever the
 * source zone disappears or the counter range changes, and on explicit
 * reset (e.g. resume from suspend). Until two valid samples of the same
 * source/range exist, valid stays false — callers must display
 * "unavailable", never 0 W or a previous reading. Non-finite results are
 * rejected. */
void pc_power_sample_init(pc_power_sample *s)
{
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
}

void pc_power_sample_reset(pc_power_sample *s)
{
    if (s == NULL) {
        return;
    }
    s->primed = false;
    s->valid = false;
    s->power_w = 0.0;
    s->prev_uj = 0;
    s->prev_ts = 0.0;
    s->range_uj = 0;
    s->zone_idx = -1;
    s->src_dir[0] = '\0';
}

void pc_power_sample_update(pc_power_sample *s, const pc_rapl_system *sys, double now_s)
{
    if (s == NULL) {
        return;
    }
    if (!isfinite(now_s)) {
        s->valid = false;
        return;
    }
    if (sys == NULL || sys->count <= 0 || sys->energy_idx < 0 ||
        sys->energy_idx >= sys->count) {
        /* source disappeared: drop the sample so nothing stale is shown */
        pc_power_sample_reset(s);
        return;
    }
    const pc_rapl_zone *z = &sys->zones[sys->energy_idx];
    if (!z->has_energy) {
        pc_power_sample_reset(s);
        return;
    }
    /* R4-05: the sample is keyed by stable source identity (sysfs path) AND
     * slot AND counter range — a different backend/package at the same slot,
     * the same source at a different slot, or a range change all invalidate
     * and re-prime; unrelated counters are never combined */
    if (s->primed && (s->zone_idx != sys->energy_idx || s->range_uj != z->max_energy_range_uj ||
                       strcmp(s->src_dir, z->dir) != 0)) {
        pc_power_sample_reset(s);
    }
    if (s->primed) {
        double w = pc_energy_power_w(s->prev_uj, z->energy_uj, z->max_energy_range_uj,
                                     now_s - s->prev_ts);
        if (w >= 0.0 && isfinite(w)) {
            s->power_w = w;
            s->valid = true;
        } else {
            s->valid = false;
        }
    }
    s->prev_uj = z->energy_uj;
    s->range_uj = z->max_energy_range_uj;
    s->zone_idx = sys->energy_idx;
    pc_copy(s->src_dir, sizeof(s->src_dir), z->dir);
    s->prev_ts = now_s;
    s->primed = true;
}
