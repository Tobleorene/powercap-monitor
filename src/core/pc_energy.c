#define _GNU_SOURCE

#include "pc_core.h"

#include <math.h>

double pc_energy_power_w(uint64_t prev_uj, uint64_t cur_uj, uint64_t max_range_uj, double dt_s)
{
    if (!isfinite(dt_s) || !(dt_s > 0.0)) {
        return -1.0;
    }
    uint64_t delta = 0;
    if (cur_uj >= prev_uj) {
        delta = cur_uj - prev_uj;
        if (max_range_uj > 0 && delta > max_range_uj) {
            return -1.0;
        }
    } else if (max_range_uj > 0) {
        if (prev_uj > max_range_uj) {
            return -1.0;
        }
        delta = (max_range_uj - prev_uj) + cur_uj;
    } else {
        return -1.0;
    }
    return ((double)delta / 1000000.0) / dt_s;
}
