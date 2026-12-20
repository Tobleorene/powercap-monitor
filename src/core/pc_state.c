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

/* ---- F1: strict, transactional parsing of the persisted state file -------
 * ONE shared validator is used by BOTH loaders (pc_state_load and
 * pc_state_load_zones), so the two can never disagree about the validity of
 * a recognized field. Rules:
 *  - the file must exist and fit entirely in the read buffer (truncation is
 *    rejected, never silently accepted);
 *  - every line must be a well-formed "key=value" record with a non-empty
 *    key (a malformed line is rejected, never skipped);
 *  - recognized global keys (limit_uw, orig_pl4_uw, orig_pl1_uw, orig_pl2_uw)
 *    require EXACT key syntax and complete numeric conversion with range
 *    check [0, PC_MAX_SANE_POWER_UW]; a malformed recognized field is
 *    rejected, never silently ignored; duplicates are rejected with
 *    presence tracked SEPARATELY from value, so a duplicate zero field or a
 *    malformed duplicate is still a duplicate;
 *  - the target field limit_uw must be PRESENT (0 is a valid inactive cap);
 *    the legacy stock globals are optional (old files may lack them — missing
 *    stock is never invented) but are validated strictly when present;
 *  - zone.<id>.pl1_uw / zone.<id>.pl2_uw lines require an exact suffix (a
 *    trailing ".pl1_uw.extra" is an unrecognized suffix, not a pl1 line), a
 *    non-empty well-formed sysfs-basename id, a well-formed in-range value,
 *    no duplicate (id,field), no more than PC_RAPL_MAX_ZONES zones, and each
 *    zone must carry BOTH paired fields;
 *  - unknown non-zone keys are tolerated for forward compatibility
 *    (documented; this preserves the accepted legacy migration shape) but
 *    they must still be well-formed lines and never weaken known fields.
 * On ANY failure — including early I/O failure (absent/unreadable file) —
 * every supplied output is cleared and false is returned; a caller can never
 * mistake a partially parsed record for valid state. */
typedef struct {
    int64_t limit_uw;
    int64_t pl4_uw;
    int64_t pl1_uw;
    int64_t pl2_uw;
    pc_zone_stock zones[PC_RAPL_MAX_ZONES];
    bool z_pl1_seen[PC_RAPL_MAX_ZONES];
    bool z_pl2_seen[PC_RAPL_MAX_ZONES];
    int zn;
} pc_state_record;

static bool pc_state_value(const char *val, int64_t *out)
{
    int64_t v = 0;
    if (!pc_parse_i64(val, &v)) {
        return false;
    }
    if (v < 0 || v > PC_MAX_SANE_POWER_UW) {
        return false;
    }
    *out = v;
    return true;
}

/* exact zone suffix match: rest must END with ".pl1_uw" or ".pl2_uw" and
 * leave a non-empty id; anything else (e.g. ".pl1_uw.extra") is rejected */
static bool pc_state_zone_key(const char *rest, bool *is_pl1, size_t *idlen)
{
    size_t rlen = strlen(rest);
    if (rlen <= 7) {
        return false;
    }
    if (strcmp(rest + rlen - 7, ".pl1_uw") == 0) {
        *is_pl1 = true;
        *idlen = rlen - 7;
        return true;
    }
    if (strcmp(rest + rlen - 7, ".pl2_uw") == 0) {
        *is_pl1 = false;
        *idlen = rlen - 7;
        return true;
    }
    return false;
}

static bool pc_state_parse(const pc_paths *p, pc_state_record *rec)
{
    char path[PC_PATH_MAX];
    if (pc_state_file(p, path, sizeof(path)) == NULL) {
        return false;
    }
    struct stat stt;
    if (stat(path, &stt) != 0 || stt.st_size < 0) {
        return false; /* absent or unreadable: early I/O failure */
    }
    char buf[8192];
    if ((uintmax_t)stt.st_size >= (uintmax_t)sizeof(buf)) {
        return false; /* would be truncated: reject, never half-parse */
    }
    if (!pc_read_text(path, buf, sizeof(buf))) {
        return false;
    }
    memset(rec, 0, sizeof(*rec));
    bool seen_limit = false;
    bool seen_pl4 = false;
    bool seen_pl1 = false;
    bool seen_pl2 = false;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line != NULL;
         line = strtok_r(NULL, "\n", &save)) {
        char *eq = strchr(line, '=');
        if (eq == NULL || eq == line) {
            return false; /* malformed line or empty key */
        }
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;
        int64_t v = 0;
        if (strcmp(key, "limit_uw") == 0) {
            if (seen_limit || !pc_state_value(val, &v)) {
                return false;
            }
            seen_limit = true;
            rec->limit_uw = v;
        } else if (strcmp(key, "orig_pl4_uw") == 0) {
            if (seen_pl4 || !pc_state_value(val, &v)) {
                return false;
            }
            seen_pl4 = true;
            rec->pl4_uw = v;
        } else if (strcmp(key, "orig_pl1_uw") == 0) {
            if (seen_pl1 || !pc_state_value(val, &v)) {
                return false;
            }
            seen_pl1 = true;
            rec->pl1_uw = v;
        } else if (strcmp(key, "orig_pl2_uw") == 0) {
            if (seen_pl2 || !pc_state_value(val, &v)) {
                return false;
            }
            seen_pl2 = true;
            rec->pl2_uw = v;
        } else if (strncmp(key, "zone.", 5) == 0) {
            bool is_pl1 = false;
            size_t idlen = 0;
            if (!pc_state_zone_key(key + 5, &is_pl1, &idlen)) {
                return false; /* unrecognized zone suffix */
            }
            if (idlen >= PC_NAME_MAX) {
                return false;
            }
            for (size_t i = 0; i < idlen; i++) {
                unsigned char c = (unsigned char)(key + 5)[i];
                if (c == '/' || c == ' ' || c < 0x20 || c == 0x7f) {
                    return false; /* malformed zone identifier ('\t' < 0x20) */
                }
            }
            if (!pc_state_value(val, &v)) {
                return false;
            }
            int ex = -1;
            for (int k = 0; k < rec->zn; k++) {
                if (strlen(rec->zones[k].id) == idlen &&
                    strncmp(rec->zones[k].id, key + 5, idlen) == 0) {
                    ex = k;
                    break;
                }
            }
            if (ex < 0) {
                if (rec->zn >= PC_RAPL_MAX_ZONES) {
                    return false; /* too many zones: refuse truncation */
                }
                ex = rec->zn;
                rec->zn++;
                memcpy(rec->zones[ex].id, key + 5, idlen);
                rec->zones[ex].id[idlen] = '\0';
            }
            if (is_pl1) {
                if (rec->z_pl1_seen[ex]) {
                    return false; /* duplicate field (presence, not value) */
                }
                rec->z_pl1_seen[ex] = true;
                rec->zones[ex].pl1_uw = v;
            } else {
                if (rec->z_pl2_seen[ex]) {
                    return false;
                }
                rec->z_pl2_seen[ex] = true;
                rec->zones[ex].pl2_uw = v;
            }
        } else {
            /* unknown non-zone key: tolerated (documented forward-compat),
             * but it must still be a well-formed line checked above */
        }
    }
    if (!seen_limit) {
        return false; /* target field required; 0 is a valid inactive cap */
    }
    for (int k = 0; k < rec->zn; k++) {
        if (!rec->z_pl1_seen[k] || !rec->z_pl2_seen[k]) {
            return false; /* unpaired per-zone fields */
        }
    }
    return true;
}

static void pc_state_clear_outputs(int64_t *a, int64_t *b, int64_t *c, int64_t *d,
                                   pc_zone_stock *zones, int max, int *n)
{
    if (a != NULL) {
        *a = 0;
    }
    if (b != NULL) {
        *b = 0;
    }
    if (c != NULL) {
        *c = 0;
    }
    if (d != NULL) {
        *d = 0;
    }
    if (n != NULL) {
        *n = 0;
    }
    if (zones != NULL && max > 0) {
        memset(zones, 0, (size_t)max * sizeof(*zones));
    }
}

/* R4-03/K12 + F1: parse through the shared validator and commit ONLY on
 * complete success. Public contract preserved: returns true for a valid
 * record carrying an ACTIVE cap (limit_uw > 0); a valid inactive record
 * (limit_uw = 0) returns false with its outputs still set; an absent or
 * invalid file returns false with ALL outputs cleared (including on early
 * I/O failure). */
bool pc_state_load(const pc_paths *p, int64_t *limit_uw, int64_t *orig_pl4_uw,
                   int64_t *orig_pl1_uw, int64_t *orig_pl2_uw)
{
    pc_state_record rec;
    if (!pc_state_parse(p, &rec)) {
        pc_state_clear_outputs(limit_uw, orig_pl4_uw, orig_pl1_uw, orig_pl2_uw, NULL, 0, NULL);
        return false;
    }
    if (limit_uw != NULL) {
        *limit_uw = rec.limit_uw;
    }
    if (orig_pl4_uw != NULL) {
        *orig_pl4_uw = rec.pl4_uw;
    }
    if (orig_pl1_uw != NULL) {
        *orig_pl1_uw = rec.pl1_uw;
    }
    if (orig_pl2_uw != NULL) {
        *orig_pl2_uw = rec.pl2_uw;
    }
    return rec.limit_uw > 0;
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

/* R4-03/K3: merge persisted stock into observed as a UNION — per-zone max for
 * zones present in both, and persisted entries for zones currently OFFLINE
 * are kept (appended), so a restart with a missing backend never discards its
 * snapshot. A stock snapshot is an observed baseline, not a guaranteed factory
 * default; we never invent values for unmatched zones. */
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

/* append persisted entries whose zone is not currently observed;
 * returns the new total count, capped at max */
int pc_stock_merge_offline(pc_zone_stock *zones, int n, int max,
                           const pc_zone_stock *persisted, int pn)
{
    if (zones == NULL || persisted == NULL) {
        return n;
    }
    for (int i = 0; i < pn; i++) {
        if (pc_stock_find(zones, n, persisted[i].id) != NULL) {
            continue;
        }
        if (n >= max) {
            break;
        }
        zones[n] = persisted[i];
        n++;
    }
    return n;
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

/* R4-03/K12 + F1: same shared validator as pc_state_load, so both loaders
 * agree on every recognized field. Returns true only for a COMPLETE valid
 * record (target present; paired per-zone fields; no duplicates, malformed
 * values, malformed zone ids/suffixes or truncation). On any failure —
 * including early I/O failure — limit_uw, orig_pl4_uw, zones[] and *n are
 * ALL cleared and false is returned; callers must check the return status
 * before using any output. */
bool pc_state_load_zones(const pc_paths *p, int64_t *limit_uw, int64_t *orig_pl4_uw,
                         pc_zone_stock *zones, int max, int *n)
{
    pc_state_record rec;
    if (!pc_state_parse(p, &rec) || (max > 0 && rec.zn > max)) {
        /* parse failure OR more zones than the caller's array holds:
         * never truncate — clear everything and fail */
        pc_state_clear_outputs(limit_uw, orig_pl4_uw, NULL, NULL, zones, max, n);
        return false;
    }
    if (limit_uw != NULL) {
        *limit_uw = rec.limit_uw;
    }
    if (orig_pl4_uw != NULL) {
        *orig_pl4_uw = rec.pl4_uw;
    }
    if (n != NULL) {
        *n = rec.zn;
    }
    if (zones != NULL && max > 0) {
        int cp = rec.zn < max ? rec.zn : max;
        memcpy(zones, rec.zones, (size_t)cp * sizeof(*zones));
    }
    return true;
}
