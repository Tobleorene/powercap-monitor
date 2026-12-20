#define _GNU_SOURCE

#include "pc_core.h"

#include <math.h>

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
