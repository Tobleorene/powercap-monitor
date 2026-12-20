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
