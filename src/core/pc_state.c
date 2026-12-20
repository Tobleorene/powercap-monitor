#define _GNU_SOURCE

#include "pc_core.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

const char *pc_state_file(const pc_paths *p, char *buf, size_t bufsz)
{
    if (pc_join(buf, bufsz, p->state_dir, "limit.conf") != 0) {
        return NULL;
    }
    return buf;
}

bool pc_state_save(const pc_paths *p, int64_t limit_uw, int64_t orig_pl4_uw,
                   int64_t orig_pl1_uw, int64_t orig_pl2_uw)
{
    char path[PC_PATH_MAX];
    if (pc_state_file(p, path, sizeof(path)) == NULL) {
        return false;
    }
    if (mkdir(p->state_dir, 0755) != 0 && !pc_path_is_dir(p->state_dir)) {
        return false;
    }
    char text[320];
    snprintf(text, sizeof(text),
             "limit_uw=%lld\norig_pl4_uw=%lld\norig_pl1_uw=%lld\norig_pl2_uw=%lld\n",
             (long long)limit_uw, (long long)orig_pl4_uw,
             (long long)orig_pl1_uw, (long long)orig_pl2_uw);
    return pc_atomic_write(path, text, 0644);
}

bool pc_state_load(const pc_paths *p, int64_t *limit_uw, int64_t *orig_pl4_uw,
                   int64_t *orig_pl1_uw, int64_t *orig_pl2_uw)
{
    char path[PC_PATH_MAX];
    if (pc_state_file(p, path, sizeof(path)) == NULL) {
        return false;
    }
    char buf[512];
    if (!pc_read_text(path, buf, sizeof(buf))) {
        return false;
    }
    bool got_limit = false;
    bool seen_limit = false;
    bool seen_pl4 = false;
    bool seen_pl1 = false;
    bool seen_pl2 = false;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line != NULL;
         line = strtok_r(NULL, "\n", &save)) {
        char *eq = strchr(line, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;
        int64_t v = 0;
        if (!pc_parse_i64(val, &v)) {
            continue;
        }
        bool dup = false;
        bool sane = v >= 0 && v <= PC_MAX_SANE_POWER_UW;
        if (strcmp(key, "limit_uw") == 0) {
            dup = seen_limit;
            seen_limit = true;
            if (!dup && sane && v > 0) {
                *limit_uw = v;
                got_limit = true;
            }
        } else if (strcmp(key, "orig_pl4_uw") == 0) {
            dup = seen_pl4;
            seen_pl4 = true;
            if (!dup && sane) {
                *orig_pl4_uw = v;
            }
        } else if (strcmp(key, "orig_pl1_uw") == 0) {
            dup = seen_pl1;
            seen_pl1 = true;
            if (!dup && sane) {
                *orig_pl1_uw = v;
            }
        } else if (strcmp(key, "orig_pl2_uw") == 0) {
            dup = seen_pl2;
            seen_pl2 = true;
            if (!dup && sane) {
                *orig_pl2_uw = v;
            }
        }
        if (dup) {
            *limit_uw = 0;
            *orig_pl4_uw = 0;
            *orig_pl1_uw = 0;
            *orig_pl2_uw = 0;
            return false;
        }
    }
    return got_limit;
}

pc_mode pc_capability_mode(const pc_paths *p)
{
    pc_rapl_system sys;
    if (pc_rapl_scan(p, &sys) <= 0) {
        return PC_MODE_READONLY;
    }
    for (int i = 0; i < sys.count; i++) {
        if (sys.zones[i].is_control) {
            return PC_MODE_FULL;
        }
    }
    return PC_MODE_READONLY;
}

/* ---- Q3-04: per-zone stock persistence keyed by stable zone identity ----
 * File format (superset of the legacy 4-key format, which is still written
 * for backward compatibility):
 *   limit_uw=N  orig_pl4_uw=N  orig_pl1_uw=N  orig_pl2_uw=N   (globals =
 *   max over zones, legacy readers only)
 *   zone.<id>.pl1_uw=N   zone.<id>.pl2_uw=N                    (per-zone)
 * where <id> is the sysfs entry basename, e.g. "intel-rapl:0". */

static const char *zone_id_of(const pc_rapl_zone *z)
{
    const char *slash = strrchr(z->dir, '/');
    return slash != NULL ? slash + 1 : z->dir;
}

const pc_zone_stock *pc_stock_find(const pc_zone_stock *zones, int n, const char *id)
{
    if (zones == NULL || id == NULL) {
        return NULL;
    }
    for (int i = 0; i < n; i++) {
        if (strcmp(zones[i].id, id) == 0) {
            return &zones[i];
        }
    }
    return NULL;
}

int pc_stock_capture(const pc_paths *p, const pc_rapl_system *sys, pc_zone_stock *out, int max)
{
    (void)p;
    if (sys == NULL || out == NULL || max <= 0) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < sys->count && n < max; i++) {
        const pc_rapl_zone *z = &sys->zones[i];
        if (!z->present || z->pl1_uw <= 0 || z->pl2_uw <= 0) {
            continue;
        }
        if (z->pl1_uw > PC_MAX_SANE_POWER_UW || z->pl2_uw > PC_MAX_SANE_POWER_UW) {
            continue;
        }
        pc_copy(out[n].id, sizeof(out[n].id), zone_id_of(z));
        out[n].pl1_uw = z->pl1_uw;
        out[n].pl2_uw = z->pl2_uw;
        n++;
    }
    return n;
}

/* merge persisted stock into observed: per-zone max, so a restart after a
 * low cap never shrinks the remembered stock values */
void pc_stock_merge(pc_zone_stock *zones, int n, const pc_zone_stock *persisted, int pn)
{
    if (zones == NULL) {
        return;
    }
    for (int i = 0; i < n; i++) {
        const pc_zone_stock *ps = pc_stock_find(persisted, pn, zones[i].id);
        if (ps == NULL) {
            continue;
        }
        if (ps->pl1_uw > zones[i].pl1_uw) {
            zones[i].pl1_uw = ps->pl1_uw;
        }
        if (ps->pl2_uw > zones[i].pl2_uw) {
            zones[i].pl2_uw = ps->pl2_uw;
        }
    }
}

bool pc_state_save_zones(const pc_paths *p, int64_t limit_uw, int64_t orig_pl4_uw,
                         const pc_zone_stock *zones, int n)
{
    char path[PC_PATH_MAX];
    if (pc_state_file(p, path, sizeof(path)) == NULL) {
        return false;
    }
    if (mkdir(p->state_dir, 0755) != 0 && !pc_path_is_dir(p->state_dir)) {
        return false;
    }
    int64_t gpl1 = 0;
    int64_t gpl2 = 0;
    for (int i = 0; i < n; i++) {
        if (zones[i].pl1_uw > gpl1) {
            gpl1 = zones[i].pl1_uw;
        }
        if (zones[i].pl2_uw > gpl2) {
            gpl2 = zones[i].pl2_uw;
        }
    }
    char text[2048];
    size_t len = 0;
    int off = snprintf(text, sizeof(text),
                       "limit_uw=%lld\norig_pl4_uw=%lld\norig_pl1_uw=%lld\norig_pl2_uw=%lld\n",
                       (long long)limit_uw, (long long)orig_pl4_uw,
                       (long long)gpl1, (long long)gpl2);
    if (off < 0 || (size_t)off >= sizeof(text)) {
        return false;
    }
    len = (size_t)off;
    for (int i = 0; i < n; i++) {
        char line[PC_NAME_MAX + 80];
        /* bounded %.255s keeps -Wformat-truncation provably quiet under
         * _FORTIFY_SOURCE=3: 5 + 255 + 8 + 20 + 1 = 289 <= sizeof(line) */
        int l = snprintf(line, sizeof(line), "zone.%.255s.pl1_uw=%lld\n",
                         zones[i].id, (long long)zones[i].pl1_uw);
        if (l < 0 || (size_t)l >= sizeof(line) || len + (size_t)l >= sizeof(text)) {
            return false;
        }
        memcpy(text + len, line, (size_t)l);
        len += (size_t)l;
        text[len] = '\0';
        l = snprintf(line, sizeof(line), "zone.%.255s.pl2_uw=%lld\n",
                     zones[i].id, (long long)zones[i].pl2_uw);
        if (l < 0 || (size_t)l >= sizeof(line) || len + (size_t)l >= sizeof(text)) {
            return false;
        }
        memcpy(text + len, line, (size_t)l);
        len += (size_t)l;
        text[len] = '\0';
    }
    return pc_atomic_write(path, text, 0644);
}

bool pc_state_load_zones(const pc_paths *p, int64_t *limit_uw, int64_t *orig_pl4_uw,
                         pc_zone_stock *zones, int max, int *n)
{
    char path[PC_PATH_MAX];
    if (pc_state_file(p, path, sizeof(path)) == NULL) {
        return false;
    }
    char buf[4096];
    if (!pc_read_text(path, buf, sizeof(buf))) {
        return false;
    }
    if (limit_uw != NULL) {
        *limit_uw = 0;
    }
    if (orig_pl4_uw != NULL) {
        *orig_pl4_uw = 0;
    }
    int zn = 0;
    if (n != NULL) {
        *n = 0;
    }
    if (zones != NULL && max > 0) {
        memset(zones, 0, (size_t)max * sizeof(*zones));
    }
    bool seen_limit = false;
    bool seen_pl4 = false;
    bool got_limit = false;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line != NULL;
         line = strtok_r(NULL, "\n", &save)) {
        char *eq = strchr(line, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;
        int64_t v = 0;
        if (!pc_parse_i64(val, &v)) {
            continue;
        }
        bool sane = v >= 0 && v <= PC_MAX_SANE_POWER_UW;
        if (strcmp(key, "limit_uw") == 0) {
            if (seen_limit || !sane) {
                return false;
            }
            seen_limit = true;
            if (limit_uw != NULL) {
                *limit_uw = v;
            }
            got_limit = v > 0;
        } else if (strcmp(key, "orig_pl4_uw") == 0) {
            if (seen_pl4 || !sane) {
                return false;
            }
            seen_pl4 = true;
            if (orig_pl4_uw != NULL) {
                *orig_pl4_uw = v;
            }
        } else if (strncmp(key, "zone.", 5) == 0) {
            const char *rest = key + 5;
            bool is_pl1 = false;
            size_t idlen = 0;
            const char *suffix = strstr(rest, ".pl1_uw");
            if (suffix != NULL) {
                is_pl1 = true;
                idlen = (size_t)(suffix - rest);
            } else {
                suffix = strstr(rest, ".pl2_uw");
                if (suffix != NULL) {
                    idlen = (size_t)(suffix - rest);
                }
            }
            if (suffix == NULL || idlen == 0 || idlen >= PC_NAME_MAX || !sane) {
                return false;
            }
            char id[PC_NAME_MAX];
            memcpy(id, rest, idlen);
            id[idlen] = '\0';
            int ex = -1;
            for (int k = 0; k < zn; k++) {
                if (strcmp(zones[k].id, id) == 0) {
                    ex = k;
                    break;
                }
            }
            if (ex >= 0) {
                /* same zone may appear twice (pl1 + pl2); duplicate field is
                 * a corrupt file */
                if ((is_pl1 && zones[ex].pl1_uw != 0) ||
                    (!is_pl1 && zones[ex].pl2_uw != 0)) {
                    return false;
                }
                if (is_pl1) {
                    zones[ex].pl1_uw = v;
                } else {
                    zones[ex].pl2_uw = v;
                }
            } else {
                if (zn >= max) {
                    return false;
                }
                pc_copy(zones[zn].id, sizeof(zones[zn].id), id);
                zones[zn].pl1_uw = is_pl1 ? v : 0;
                zones[zn].pl2_uw = is_pl1 ? 0 : v;
                zn++;
            }
        }
        /* legacy orig_pl1_uw/orig_pl2_uw and unknown keys: accepted, the
         * globals are recomputed from zone.* entries (or kept as fallback) */
    }
    if (n != NULL) {
        *n = zn;
    }
    (void)got_limit;
    return true;
}
