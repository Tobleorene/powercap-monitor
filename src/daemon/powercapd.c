#define _GNU_SOURCE

#include "pc_core.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/types.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <systemd/sd-daemon.h>
#include <unistd.h>

#define PC_DBUS_PATH "/io/github/powercap/Daemon"
#define PC_DBUS_IFACE "io.github.powercap.Daemon"
#define PC_ACTION_SET_LIMIT "io.github.powercap.daemon.set-limit"
#define PC_ACTION_READ "io.github.powercap.daemon.read-status"
#define PC_ACTION_RESTORE_STOCK "io.github.powercap.daemon.restore-stock"
#define PC_WATCHDOG_INTERVAL_US (15ULL * 1000ULL * 1000ULL)

typedef struct {
    sd_event *event;
    sd_bus *bus;
    pc_paths paths;
    pc_rapl_system rapl;
    double current_limit_w;
    int64_t last_applied_uw;
    int64_t orig_pl4_uw;
    int64_t stock_pl1_uw;
    int64_t stock_pl2_uw;
    pc_zone_stock stocks[PC_RAPL_MAX_ZONES];
    int stock_n;
    bool stocks_per_zone; /* state file carried zone.* entries (modern format) */
    /* R4-02: inventory of known required zone identities (sysfs entry
     * basenames) across scans, seeded from persisted zone.* entries; a known
     * member that temporarily disappears is never silently dropped */
    char known_req[PC_RAPL_MAX_ZONES][PC_NAME_MAX];
    int known_req_n;
    bool have_limit;
    bool drift_seen;
    sd_event_source *watchdog;
    pc_power_sample power;
} app_state;

static double monotonic_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

static void update_power_sample(app_state *st, const pc_rapl_system *sys)
{
    /* Q3-05: validity tracked by the sample itself; invalid means callers
     * must show "unavailable", never 0 W or a stale reading */
    pc_power_sample_update(&st->power, sys, monotonic_now());
}

static bool system_has_control_zone(const pc_rapl_system *sys)
{
    if (sys == NULL) {
        return false;
    }
    for (int i = 0; i < sys->count; i++) {
        if (sys->zones[i].is_control) {
            return true;
        }
    }
    return false;
}

static bool sane_uw(int64_t v)
{
    return v > 0 && v <= PC_MAX_SANE_POWER_UW;
}

/* scan, stamp persisted per-zone stock PL1/PL2 (keyed by sysfs entry
 * basename), and update the known-required identity inventory.
 * R4-03: with a modern (zone.*) state file, an unmatched zone gets NO stock —
 * its identity is unknown and restore must refuse rather than assign another
 * backend's values; legacy files still seed from the global values.
 * R4-02: every scanned required zone is added to the inventory. */
static int scan_with_stock(app_state *st, pc_rapl_system *sys)
{
    int n = pc_rapl_scan(&st->paths, sys);
    for (int i = 0; i < n; i++) {
        const char *slash = strrchr(sys->zones[i].dir, '/');
        const char *base = slash != NULL ? slash + 1 : sys->zones[i].dir;
        const pc_zone_stock *ps = pc_stock_find(st->stocks, st->stock_n, base);
        if (ps != NULL) {
            sys->zones[i].stock_pl1_uw = ps->pl1_uw;
            sys->zones[i].stock_pl2_uw = ps->pl2_uw;
        } else if (!st->stocks_per_zone) {
            sys->zones[i].stock_pl1_uw = st->stock_pl1_uw;
            sys->zones[i].stock_pl2_uw = st->stock_pl2_uw;
        } else {
            sys->zones[i].stock_pl1_uw = 0;
            sys->zones[i].stock_pl2_uw = 0;
        }
        if (pc_zone_required(&sys->zones[i]) && st->known_req_n < PC_RAPL_MAX_ZONES) {
            bool seen = false;
            for (int k = 0; k < st->known_req_n; k++) {
                if (strcmp(st->known_req[k], base) == 0) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                pc_copy(st->known_req[st->known_req_n], PC_NAME_MAX, base);
                st->known_req_n++;
            }
        }
    }
    return n;
}

/* R4-02: collect known required identities missing from this scan */
static int inventory_missing(const app_state *st, const pc_rapl_system *sys,
                             const char *out_ids[], int max)
{
    int n = 0;
    for (int k = 0; k < st->known_req_n && n < max; k++) {
        bool present = false;
        for (int i = 0; sys != NULL && i < sys->count; i++) {
            const char *slash = strrchr(sys->zones[i].dir, '/');
            const char *base = slash != NULL ? slash + 1 : sys->zones[i].dir;
            if (strcmp(base, st->known_req[k]) == 0 && pc_zone_required(&sys->zones[i])) {
                present = true;
                break;
            }
        }
        if (!present) {
            out_ids[n++] = st->known_req[k];
        }
    }
    return n;
}

static int reapply_limit(app_state *st, bool announce)
{
    if (!st->have_limit || st->current_limit_w <= 0.0) {
        return 0;
    }
    if (scan_with_stock(st, &st->rapl) <= 0) {
        fprintf(stderr, "powercapd: no RAPL package zone; running read-only\n");
        return 0;
    }
    if (!system_has_control_zone(&st->rapl)) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        fprintf(stderr, "powercapd: no writable RAPL control zone (%s); read-only\n", backend);
        return 0;
    }
    /* F2: a known required backend missing from this scan makes enforcement
     * incomplete; it must be reported as degraded, never as full enforcement */
    const char *missing[PC_RAPL_MAX_ZONES];
    int n_missing = inventory_missing(st, &st->rapl, missing, PC_RAPL_MAX_ZONES);
    int64_t applied = 0;
    int preserved = 0;
    bool partial = false;
    int64_t ceiling_uw = (int64_t)(st->current_limit_w * 1000000.0);
    if (!pc_rapl_enforce_ceiling_ex(&st->paths, &st->rapl, ceiling_uw, &applied, &preserved, &partial)) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        fprintf(stderr, "powercapd: enforce failed%s (%s); firmware lock, unknown bounds, "
                        "below-minimum ceiling or unavailable zone\n",
                partial ? " partially" : "", backend);
        return -EIO;
    }
    /* F2: last_applied_uw is the EFFECTIVE observed ceiling — kept distinct
     * from the durable user intent (current_limit_w) */
    st->last_applied_uw = applied;
    if (preserved > 0) {
        fprintf(stderr, "powercapd: external protective limit detected on %d zone(s); preserving lower limit\n",
                preserved);
    }
    /* F2: persist the COMMITTED target (ceiling_uw), never a temporary
     * clamped effective ceiling — only an explicit user SetLimitWatts may
     * replace the durable target; automatic boot/watchdog/resume/CLI reapply
     * must not */
    if (!pc_state_save_zones(&st->paths, ceiling_uw, st->orig_pl4_uw, st->stocks, st->stock_n)) {
        fprintf(stderr, "powercapd: enforced %.1f W but failed to persist committed target %.1f W\n",
                (double)applied / 1000000.0, (double)ceiling_uw / 1000000.0);
    }
    if (announce) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        if (n_missing > 0 || partial || applied != ceiling_uw) {
            fprintf(stderr, "powercapd: enforced cap %.1f W (effective) on available control zones [%s]; "
                            "DEGRADED/incomplete: %d known required backend(s) unavailable%s; "
                            "committed target %.1f W preserved (PL4 preserved at %.1f W)\n",
                    (double)applied / 1000000.0, backend, n_missing,
                    partial ? ", partial writes" : "",
                    (double)ceiling_uw / 1000000.0, (double)st->orig_pl4_uw / 1000000.0);
        } else {
            fprintf(stderr, "powercapd: enforced cap %.1f W (ceiling) on control zones [%s] (PL4 preserved at %.1f W)\n",
                    (double)applied / 1000000.0, backend, (double)st->orig_pl4_uw / 1000000.0);
        }
    }
    return 0;
}

static int watchdog_cb(sd_event_source *s, uint64_t usec, void *userdata)
{
    app_state *st = userdata;
    if (st->have_limit) {
        pc_rapl_system sys;
        /* drift = a required zone was RAISED above the enforced ceiling.
         * Persistent lower external limits are compliant: no drift flag,
         * no repeated writes. drift_seen reflects the CURRENT tick only. */
        bool drifted = st->last_applied_uw == 0;
        if (st->last_applied_uw > 0 && scan_with_stock(st, &sys) > 0) {
            drifted = pc_rapl_check_drift(&st->paths, &sys, st->last_applied_uw);
            if (drifted) {
                fprintf(stderr, "powercapd: watchdog detected external override (EC/thermald drift)\n");
            }
            update_power_sample(st, &sys);
        } else {
            update_power_sample(st, NULL);
        }
        st->drift_seen = drifted;
        if (drifted) {
            reapply_limit(st, true);
        }
    }
    /* sd_event_add_time is one-shot: re-arm for the next 15 s tick */
    int rr = sd_event_source_set_time(s, usec + PC_WATCHDOG_INTERVAL_US);
    if (rr >= 0) {
        rr = sd_event_source_set_enabled(s, SD_EVENT_ON);
    }
    (void)rr;
    return 0;
}

typedef struct {
    app_state *st;
    sd_bus_message *m;
    sd_bus_slot *slot;
    bool restore;
    double watts;
} auth_request;

static void auth_request_free(auth_request *ar)
{
    if (ar->slot != NULL) {
        sd_bus_slot_unref(ar->slot);
    }
    sd_bus_message_unref(ar->m);
    free(ar);
}

static int reply_set_limit(app_state *st, sd_bus_message *m, double watts, bool allowed)
{
    if (!allowed) {
        return sd_bus_reply_method_errorf(m, "org.freedesktop.PolicyKit1.Error.NotAuthorized",
                                          "not authorized");
    }
    if (scan_with_stock(st, &st->rapl) <= 0) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.NoRapl",
                                          "no RAPL package zone on this machine");
    }
    if (!system_has_control_zone(&st->rapl)) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "power cap not writable (%s); read-only", backend);
    }
    /* R4-02/I3: no explicit writes and no target persistence while a known
     * required backend is missing */
    {
        const char *missing[PC_RAPL_MAX_ZONES];
        if (inventory_missing(st, &st->rapl, missing, PC_RAPL_MAX_ZONES) > 0) {
            return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Unavailable",
                                              "known required backend %s is unavailable; no changes made",
                                              missing[0]);
        }
    }
    int64_t applied = 0;
    bool partial = false;
    if (!pc_rapl_apply_cap_ex(&st->paths, &st->rapl, watts, &applied, &partial)) {
        /* Q3-03/R4-04: sequential sysfs writes are not atomic; report partial
         * application explicitly, counting zones that actually verified */
        if (partial) {
            int done = 0;
            for (int i = 0; i < st->rapl.count; i++) {
                if (st->rapl.zones[i].verify == PC_RAPL_VERIFY_APPLIED) {
                    done++;
                }
            }
            return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Partial",
                                              "cap applied to %d zone(s) but not all "
                                              "(sequential writes are not atomic); last applied %.1f W",
                                              done, (double)applied / 1000000.0);
        }
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "firmware locked the power cap (read-back mismatch) "
                                          "or a required zone is ambiguous/unavailable");
    }
    st->last_applied_uw = applied;
    st->current_limit_w = (double)applied / 1000000.0;
    st->have_limit = true;
    if (!pc_state_save_zones(&st->paths, applied, st->orig_pl4_uw, st->stocks, st->stock_n)) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Persist",
                                          "applied %.1f W but could not persist state",
                                          (double)applied / 1000000.0);
    }
    {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        fprintf(stderr, "powercapd: enforced %.1f W on all control zones [%s] (PL4 preserved at %.1f W)\n",
                (double)applied / 1000000.0, backend, (double)st->orig_pl4_uw / 1000000.0);
    }
    return sd_bus_reply_method_return(m, NULL);
}

static int reply_restore_stock(app_state *st, sd_bus_message *m, bool allowed);

static int auth_done(sd_bus_message *reply, void *userdata, sd_bus_error *ret_error)
{
    auth_request *ar = userdata;
    if (ret_error != NULL && ret_error->name != NULL) {
        fprintf(stderr, "powercapd: polkit CheckAuthorization error: %s: %s\n",
                ret_error->name, ret_error->message != NULL ? ret_error->message : "");
    }
    if (reply != NULL && sd_bus_message_is_method_error(reply, NULL)) {
        const sd_bus_error *e = sd_bus_message_get_error(reply);
        if (e != NULL && e->name != NULL) {
            fprintf(stderr, "powercapd: polkit CheckAuthorization reply error: %s: %s\n",
                    e->name, e->message != NULL ? e->message : "");
        }
    }
    bool allowed = false;
    if (reply != NULL && !sd_bus_message_is_method_error(reply, NULL)) {
        if (sd_bus_message_enter_container(reply, SD_BUS_TYPE_STRUCT, "bba{ss}") >= 0) {
            int is_auth = 0;
            int is_challenge = 0;
            if (sd_bus_message_read(reply, "bb", &is_auth, &is_challenge) >= 0) {
                allowed = is_auth != 0;
            }
            (void)sd_bus_message_skip(reply, "a{ss}");
            (void)sd_bus_message_exit_container(reply);
        }
    }
    if (ar->restore) {
        reply_restore_stock(ar->st, ar->m, allowed);
    } else {
        reply_set_limit(ar->st, ar->m, ar->watts, allowed);
    }
    auth_request_free(ar);
    return 0;
}

static int check_polkit_async(sd_bus *bus, const char *sender, const char *action_id,
                              auth_request *ar)
{
    sd_bus_message *call = NULL;
    int r = sd_bus_message_new_method_call(
        bus, &call, "org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority",
        "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_open_container(call, SD_BUS_TYPE_STRUCT, "sa{sv}");
    if (r >= 0) {
        r = sd_bus_message_append(call, "s", "system-bus-name");
    }
    if (r >= 0) {
        r = sd_bus_message_open_container(call, 'a', "{sv}");
    }
    if (r >= 0) {
        r = sd_bus_message_open_container(call, 'e', "sv");
    }
    if (r >= 0) {
        r = sd_bus_message_append(call, "s", "name");
    }
    if (r >= 0) {
        r = sd_bus_message_open_container(call, 'v', "s");
    }
    if (r >= 0) {
        r = sd_bus_message_append(call, "s", sender);
    }
    if (r >= 0) {
        sd_bus_message_close_container(call);
        sd_bus_message_close_container(call);
        sd_bus_message_close_container(call);
        r = sd_bus_message_close_container(call);
    }
    if (r >= 0) {
        r = sd_bus_message_append(call, "s", action_id);
    }
    if (r >= 0) {
        r = sd_bus_message_open_container(call, 'a', "{ss}");
    }
    if (r >= 0) {
        sd_bus_message_close_container(call);
        r = sd_bus_message_append(call, "u", (uint32_t)0);
    }
    if (r >= 0) {
        r = sd_bus_message_append(call, "s", "");
    }
    if (r < 0) {
        sd_bus_message_unref(call);
        return r;
    }
    r = sd_bus_call_async(bus, &ar->slot, call, auth_done, ar, 5 * 1000 * 1000ULL);
    sd_bus_message_unref(call);
    return r;
}

static bool sender_is_root(sd_bus *bus, const char *sender)
{
    sd_bus_creds *creds = NULL;
    bool is_root = false;
    if (sd_bus_get_name_creds(bus, sender, SD_BUS_CREDS_UID, &creds) >= 0) {
        uid_t uid = 0;
        if (sd_bus_creds_get_uid(creds, &uid) >= 0 && uid == 0) {
            is_root = true;
        }
        sd_bus_creds_unref(creds);
    }
    return is_root;
}

static int reply_restore_stock(app_state *st, sd_bus_message *m, bool allowed)
{
    if (!allowed) {
        return sd_bus_reply_method_errorf(m, "org.freedesktop.PolicyKit1.Error.NotAuthorized",
                                          "not authorized");
    }
    if (scan_with_stock(st, &st->rapl) <= 0) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.NoRapl",
                                          "no RAPL package zone on this machine");
    }
    if (!system_has_control_zone(&st->rapl)) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "power cap not writable (%s); read-only", backend);
    }
    /* R4-02: an incomplete required inventory blocks explicit restore */
    {
        const char *missing[PC_RAPL_MAX_ZONES];
        if (inventory_missing(st, &st->rapl, missing, PC_RAPL_MAX_ZONES) > 0) {
            return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Unavailable",
                                              "known required backend %s is unavailable; no changes made",
                                              missing[0]);
        }
    }
    /* R4-03/K5: with modern per-zone state, only matched snapshots are used
     * (global args passed as 0); a required zone without its own snapshot
     * refuses restore before any write */
    int64_t g1 = st->stocks_per_zone ? 0 : st->stock_pl1_uw;
    int64_t g2 = st->stocks_per_zone ? 0 : st->stock_pl2_uw;
    for (int i = 0; i < st->rapl.count; i++) {
        const pc_rapl_zone *z = &st->rapl.zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if (z->stock_pl1_uw <= 0 || z->stock_pl2_uw <= 0) {
            return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.NoStock",
                                              "stock PL1/PL2 unknown for zone %s; cannot restore",
                                              z->dir);
        }
    }
    bool partial = false;
    if (!pc_rapl_restore_stock_ex(&st->paths, &st->rapl, g1, g2, &partial)) {
        /* R4-04/K9-K11: on incomplete restore the committed and persisted
         * target are preserved; a runtime write failure after changes is
         * reported as Partial, not Locked */
        if (partial) {
            return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Partial",
                                              "stock restore partially applied; committed target kept");
        }
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "stock restore refused (ambiguous/unavailable required zone "
                                          "or read-back mismatch); no changes made");
    }
    /* client-visible exact vs clamped outcome (K8 contract) */
    bool any_clamped = false;
    for (int i = 0; i < st->rapl.count; i++) {
        const pc_rapl_zone *z = &st->rapl.zones[i];
        if (!pc_zone_required(z)) {
            continue;
        }
        if ((z->pl1_uw != z->stock_pl1_uw && z->stock_pl1_uw > 0) ||
            (z->pl2_uw != z->stock_pl2_uw && z->stock_pl2_uw > 0)) {
            any_clamped = true;
        }
    }
    st->have_limit = false;
    st->current_limit_w = 0.0;
    st->last_applied_uw = 0;
    if (!pc_state_save_zones(&st->paths, 0, st->orig_pl4_uw, st->stocks, st->stock_n)) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Persist",
                                          "restored stock PL1/PL2 but could not persist state");
    }
    {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        fprintf(stderr, "powercapd: restored stock on control zones [%s] (PL4 preserved at %.1f W):\n",
                backend, (double)st->orig_pl4_uw / 1000000.0);
        for (int i = 0; i < st->rapl.count; i++) {
            const pc_rapl_zone *z = &st->rapl.zones[i];
            if (!z->names_ok || z->idx_long < 0) {
                continue;
            }
            bool clamped = (z->pl1_uw != z->stock_pl1_uw && z->stock_pl1_uw > 0) ||
                           (z->pl2_uw != z->stock_pl2_uw && z->stock_pl2_uw > 0);
            fprintf(stderr, "powercapd:   zone %s: PL1=%.1f W PL2=%.1f W%s\n",
                    z->dir, (double)z->pl1_uw / 1000000.0, (double)z->pl2_uw / 1000000.0,
                    clamped ? " (clamped to zone bounds)" : "");
        }
    }
    /* R4-04: exact vs clamped restoration is part of the client-visible reply */
    return sd_bus_reply_method_return(m, "s", any_clamped ? "clamped" : "exact");
}

static int method_restore_stock(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    app_state *st = userdata;
    const char *sender = sd_bus_message_get_sender(m);
    if (sender == NULL) {
        return sd_bus_error_setf(ret_error, SD_BUS_ERROR_INVALID_ARGS, "no sender");
    }
    auth_request *ar = calloc(1, sizeof(*ar));
    if (ar == NULL) {
        return sd_bus_error_setf(ret_error, SD_BUS_ERROR_NO_MEMORY, "oom");
    }
    ar->st = st;
    ar->m = sd_bus_message_ref(m);
    ar->restore = true;
    int r = check_polkit_async(st->bus, sender, PC_ACTION_RESTORE_STOCK, ar);
    if (r < 0) {
        bool ok = sender_is_root(st->bus, sender);
        auth_request_free(ar);
        if (!ok) {
            return sd_bus_error_setf(ret_error, "org.freedesktop.PolicyKit1.Error.NotAuthorized",
                                     "not authorized");
        }
        return reply_restore_stock(st, m, true);
    }
    return 1;
}

static int method_set_limit(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    app_state *st = userdata;
    double watts = 0.0;
    int r = sd_bus_message_read(m, "d", &watts);
    if (r < 0) {
        return sd_bus_error_setf(ret_error, SD_BUS_ERROR_INVALID_ARGS,
                                 "expected a double (watts)");
    }
    if (!(watts > 0.0) || watts > 1000.0) {
        return sd_bus_error_setf(ret_error, SD_BUS_ERROR_INVALID_ARGS,
                                 "watts out of range (0, 1000]");
    }
    const char *sender = sd_bus_message_get_sender(m);
    if (sender == NULL) {
        return sd_bus_error_setf(ret_error, SD_BUS_ERROR_INVALID_ARGS, "no sender");
    }
    auth_request *ar = calloc(1, sizeof(*ar));
    if (ar == NULL) {
        return sd_bus_error_setf(ret_error, SD_BUS_ERROR_NO_MEMORY, "oom");
    }
    ar->st = st;
    ar->m = sd_bus_message_ref(m);
    ar->watts = watts;
    r = check_polkit_async(st->bus, sender, PC_ACTION_SET_LIMIT, ar);
    if (r < 0) {
        bool ok = sender_is_root(st->bus, sender);
        auth_request_free(ar);
        if (!ok) {
            return sd_bus_error_setf(ret_error, "org.freedesktop.PolicyKit1.Error.NotAuthorized",
                                     "not authorized");
        }
        return reply_set_limit(st, m, watts, true);
    }
    return 1;
}

static int append_str_prop(sd_bus_message *m, const char *key, const char *value)
{
    int r = sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(m, "s", key);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_open_container(m, 'v', "s");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(m, "s", value);
    if (r < 0) {
        return r;
    }
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    return 0;
}

static int append_double_prop(sd_bus_message *m, const char *key, double value)
{
    int r = sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(m, "s", key);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_open_container(m, 'v', "d");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(m, "d", value);
    if (r < 0) {
        return r;
    }
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    return 0;
}

static int append_bool_prop(sd_bus_message *m, const char *key, bool value)
{
    int r = sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(m, "s", key);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_open_container(m, 'v', "b");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(m, "b", value);
    if (r < 0) {
        return r;
    }
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    return 0;
}

/* Q3-02: GetStatus derives everything from a FRESH scan; if the scan fails
 * the status reports "unavailable" — stale cached zones are never reported as
 * current. The configured ceiling (LimitWatts/RequestedWatts) is kept
 * separate from the observed per-zone limits (PL1Watts/PL2Watts,
 * EffectiveWatts = observed binding PL1). */
static int method_get_status(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    pc_rapl_system fresh;
    bool scan_ok = scan_with_stock(st, &fresh) > 0;
    update_power_sample(st, scan_ok ? &fresh : NULL);
    int64_t ceiling_uw = st->have_limit ? (int64_t)(st->current_limit_w * 1000000.0) : 0;
    /* R4-02: known required members missing from this scan stay in the
     * required set as "unavailable" — RequiredZones never shrinks and full
     * enforcement is never claimed while a known backend is absent */
    const char *missing[PC_RAPL_MAX_ZONES];
    int n_missing = inventory_missing(st, scan_ok ? &fresh : NULL, missing, PC_RAPL_MAX_ZONES);
    pc_status stt;
    (void)pc_status_compute_inv(scan_ok ? &fresh : NULL, scan_ok, ceiling_uw,
                               st->last_applied_uw, missing, n_missing, &stt);
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_open_container(reply, 'a', "{sv}");
    if (r < 0) {
        sd_bus_message_unref(reply);
        return r;
    }
    char num[64];
    char zbuf[32];
    snprintf(num, sizeof(num), "%.2f", (double)ceiling_uw / 1000000.0);
    append_str_prop(reply, "LimitWatts", num);
    append_str_prop(reply, "RequestedWatts", num);
    snprintf(num, sizeof(num), "%.2f", (double)stt.effective_uw / 1000000.0);
    append_str_prop(reply, "EffectiveWatts", num);
    append_double_prop(reply, "PowerWatts", st->power.valid ? st->power.power_w : 0.0);
    append_bool_prop(reply, "PowerValid", st->power.valid);
    snprintf(zbuf, sizeof(zbuf), "%d", stt.verified);
    append_str_prop(reply, "VerifiedZones", zbuf);
    snprintf(zbuf, sizeof(zbuf), "%d", stt.required);
    append_str_prop(reply, "RequiredZones", zbuf);
    append_bool_prop(reply, "Partial", stt.partial);
    append_bool_prop(reply, "Enforcing", stt.enforcing);
    append_str_prop(reply, "Mode",
                    stt.have_zone && pc_rapl_system_required(&fresh) > 0 &&
                    system_has_control_zone(scan_ok ? &fresh : NULL) ? "full" : "read-only");
    append_str_prop(reply, "Backend", stt.backend);
    append_str_prop(reply, "Verify", pc_rapl_verify_str(stt.worst));
    append_str_prop(reply, "ZoneStatus", stt.zonestat);
    if (stt.have_zone) {
        snprintf(num, sizeof(num), "%.2f", stt.pl1_w);
        append_str_prop(reply, "PL1Watts", num);
        snprintf(num, sizeof(num), "%.2f", stt.pl2_w);
        append_str_prop(reply, "PL2Watts", num);
        snprintf(num, sizeof(num), "%.2f", stt.pl4_w);
        append_str_prop(reply, "PL4WattsPreserved", num);
        if (stt.bounds_ok) {
            append_double_prop(reply, "MinWatts", (double)stt.bounds.min_uw / 1000000.0);
            append_double_prop(reply, "MaxWatts", (double)stt.bounds.max_uw / 1000000.0);
            append_str_prop(reply, "BoundsSource",
                            stt.bounds.max_src == PC_BOUNDS_FIRMWARE ? "firmware" :
                            stt.bounds.max_src == PC_BOUNDS_OBSERVED ? "observed-default" :
                            "unknown");
        } else {
            append_double_prop(reply, "MinWatts", 0.0);
            append_double_prop(reply, "MaxWatts", 0.0);
            append_str_prop(reply, "BoundsSource", "unknown");
        }
    }
    snprintf(num, sizeof(num), "%.2f", (double)st->stock_pl1_uw / 1000000.0);
    append_str_prop(reply, "StockPL1Watts", num);
    snprintf(num, sizeof(num), "%.2f", (double)st->stock_pl2_uw / 1000000.0);
    append_str_prop(reply, "StockPL2Watts", num);
    sd_bus_message_close_container(reply);
    r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r >= 0 ? 1 : r;
}

static int method_get_bounds(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    pc_rapl_system sys;
    if (scan_with_stock(st, &sys) <= 0) {
        return sd_bus_error_setf(ret_error, "io.github.powercap.Error.NoRapl", "no RAPL zone");
    }
    int64_t mn = 0;
    int64_t mx = 0;
    if (!pc_rapl_system_bounds(&sys, &mn, &mx)) {
        return sd_bus_error_setf(ret_error, "io.github.powercap.Error.UnknownBounds",
                                 "reliable writable bounds unknown; refusing to advertise a fallback");
    }
    int r = sd_bus_reply_method_return(m, "dd", (double)mn / 1000000.0, (double)mx / 1000000.0);
    return r >= 0 ? 1 : r;
}

static const sd_bus_vtable daemon_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("SetLimitWatts", "d", NULL, method_set_limit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RestoreStock", NULL, "s", method_restore_stock, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetStatus", NULL, "a{sv}", method_get_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetBounds", NULL, "dd", method_get_bounds, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

static int set_gnome_power_profile(sd_bus *bus, const char *profile)
{
    sd_bus_message *call = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r = sd_bus_message_new_method_call(bus, &call, "net.hadess.PowerProfiles",
                                            "/net/hadess/PowerProfiles",
                                            "net.hadess.PowerProfiles", "SetProfile");
    if (r < 0) {
        return r;
    }
    sd_bus_message_append(call, "s", profile);
    r = sd_bus_call(bus, call, 2 * 1000 * 1000ULL, &error, NULL);
    sd_bus_error_free(&error);
    sd_bus_message_unref(call);
    return r;
}

static void startup_tuning(app_state *st)
{
    if (!st->have_limit) {
        return;
    }
    pc_cpu_set_no_turbo(&st->paths, true);
    pc_cpu_set_hwp_dynamic_boost(&st->paths, true);
    pc_cpu_set_boost(&st->paths, true);
    pc_cpu_set_governor(&st->paths, "powersave");
    pc_cpu_set_epp(&st->paths, "balance_performance");
    pc_cpu_apply_min_floor(&st->paths, PC_MIN_FREQ_FLOOR_KHZ);
}

static int sleep_signal_cb(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    int going_to_sleep = 0;
    if (sd_bus_message_read(m, "b", &going_to_sleep) >= 0 && !going_to_sleep) {
        /* resume: the pre-suspend energy sample is stale — drop it so the
         * GUI never shows a stale power reading across suspend */
        pc_power_sample_reset(&st->power);
        if (st->have_limit) {
            reapply_limit(st, true);
        }
    }
    return 0;
}

static int run_daemon(void)
{
    app_state st;
    memset(&st, 0, sizeof(st));
    pc_paths_init(&st.paths);
    pc_power_sample_init(&st.power);

    int r = sd_event_default(&st.event);
    if (r < 0) {
        return EXIT_FAILURE;
    }
    r = sd_bus_open_system(&st.bus);
    if (r < 0) {
        fprintf(stderr, "powercapd: cannot open system bus: %s\n", strerror(-r));
        return EXIT_FAILURE;
    }
    r = sd_bus_add_object_vtable(st.bus, NULL, PC_DBUS_PATH, PC_DBUS_IFACE, daemon_vtable, &st);
    if (r < 0) {
        fprintf(stderr, "powercapd: vtable: %s\n", strerror(-r));
        return EXIT_FAILURE;
    }
    r = sd_bus_request_name(st.bus, "io.github.powercap.Daemon", 0);
    if (r < 0) {
        fprintf(stderr, "powercapd: name: %s\n", strerror(-r));
        return EXIT_FAILURE;
    }
    r = sd_bus_attach_event(st.bus, st.event, 0);
    if (r < 0) {
        return EXIT_FAILURE;
    }

    int64_t limit_uw = 0;
    int64_t pl4 = 0;
    int64_t spl1 = 0;
    int64_t spl2 = 0;
    /* F1: both loaders share one strict validator (pc_state_parse), so the
     * zones_ok result below is the record-validity verdict for BOTH loaders;
     * this legacy call returns valid-and-ACTIVE and supplies the legacy
     * stock globals. Both results are checked before anything is activated. */
    (void)pc_state_load(&st.paths, &limit_uw, &pl4, &spl1, &spl2); /* legacy globals */
    pc_zone_stock persisted[PC_RAPL_MAX_ZONES];
    int pn = 0;
    bool zones_ok = pc_state_load_zones(&st.paths, &limit_uw, &pl4, persisted, PC_RAPL_MAX_ZONES, &pn);
    /* R4-03/K12 + F1: check the load result at EVERY boot. A present-but-corrupt
     * state file is invalid: it must not activate a limit or trigger writes.
     * Distinguish absent / invalid / valid-no-cap / valid-cap. */
    {
        char spath[PC_PATH_MAX];
        bool present = pc_state_file(&st.paths, spath, sizeof(spath)) != NULL &&
                       pc_path_exists(spath);
        if (present && !zones_ok) {
            fprintf(stderr, "powercapd: state file present but corrupt; ignoring it (no limit activated)\n");
            limit_uw = 0;
            pl4 = 0;
            pn = 0;
        }
    }
    if (limit_uw > 0) {
        st.current_limit_w = (double)limit_uw / 1000000.0;
        st.have_limit = true;
    }
    if (pc_rapl_scan(&st.paths, &st.rapl) > 0) {
        /* Q3-04: capture per-zone observed stock and merge (max) with the
         * persisted per-zone values, so a restart after a low cap never
         * shrinks the remembered stock. Legacy global stock seeds zones
         * when the state file predates per-zone persistence. */
        pc_zone_stock obs[PC_RAPL_MAX_ZONES];
        int on = pc_stock_capture(&st.paths, &st.rapl, obs, PC_RAPL_MAX_ZONES);
        pc_stock_merge(obs, on, persisted, pn);
        /* R4-03/K3: keep persisted snapshots of zones that are OFFLINE right now
         * (union), so a restart with a missing backend never discards them */
        on = pc_stock_merge_offline(obs, on, PC_RAPL_MAX_ZONES, persisted, pn);
        if (pn == 0 && sane_uw(spl1) && sane_uw(spl2)) {
            for (int i = 0; i < on; i++) {
                if (spl1 > obs[i].pl1_uw) {
                    obs[i].pl1_uw = spl1;
                }
                if (spl2 > obs[i].pl2_uw) {
                    obs[i].pl2_uw = spl2;
                }
            }
        }
        st.stock_n = on;
        if (st.stock_n > PC_RAPL_MAX_ZONES) {
            st.stock_n = PC_RAPL_MAX_ZONES;
        }
        memcpy(st.stocks, obs, (size_t)st.stock_n * sizeof(st.stocks[0]));
        /* R4-03/K5: per-zone mode whenever we hold per-zone snapshots at all
         * (not only when the loaded file had zone.* lines) — an unmatched zone
         * must get NO stock, so restore refuses instead of borrowing another
         * backend's values */
        st.stocks_per_zone = st.stock_n > 0;
        /* R4-02: persisted zone identities seed the known-required inventory */
        for (int i = 0; i < st.stock_n && st.known_req_n < PC_RAPL_MAX_ZONES; i++) {
            bool seen = false;
            for (int k = 0; k < st.known_req_n; k++) {
                if (strcmp(st.known_req[k], st.stocks[i].id) == 0) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                pc_copy(st.known_req[st.known_req_n], PC_NAME_MAX, st.stocks[i].id);
                st.known_req_n++;
            }
        }
        for (int i = 0; i < st.stock_n; i++) {
            if (st.stocks[i].pl1_uw > st.stock_pl1_uw) {
                st.stock_pl1_uw = st.stocks[i].pl1_uw;
            }
            if (st.stocks[i].pl2_uw > st.stock_pl2_uw) {
                st.stock_pl2_uw = st.stocks[i].pl2_uw;
            }
        }
        for (int i = 0; i < st.rapl.count; i++) {
            if (st.rapl.zones[i].idx_peak >= 0 && st.rapl.zones[i].pl4_uw > 0) {
                st.orig_pl4_uw = st.rapl.zones[i].pl4_uw;
                break;
            }
        }
    }
    if (st.orig_pl4_uw <= 0 && pl4 > 0) {
        st.orig_pl4_uw = pl4;
    }
    scan_with_stock(&st, &st.rapl);
    if (limit_uw > 0) {
        (void)pc_state_save_zones(&st.paths, limit_uw, st.orig_pl4_uw, st.stocks, st.stock_n);
    }
    if (st.have_limit) {
        startup_tuning(&st);
        set_gnome_power_profile(st.bus, "performance");
        reapply_limit(&st, true);
    }

    uint64_t now = 0;
    sd_event_now(st.event, CLOCK_BOOTTIME, &now);
    r = sd_event_add_time(st.event, &st.watchdog, CLOCK_BOOTTIME,
                          now + PC_WATCHDOG_INTERVAL_US, 1000000ULL,
                          watchdog_cb, &st);
    if (r < 0) {
        fprintf(stderr, "powercapd: watchdog: %s\n", strerror(-r));
        return EXIT_FAILURE;
    }

    r = sd_bus_match_signal(st.bus, NULL, "org.freedesktop.login1",
                            "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
                            "PrepareForSleep", sleep_signal_cb, &st);
    if (r < 0) {
        fprintf(stderr, "powercapd: login1 PrepareForSleep match failed: %s (watchdog still covers resume)\n",
                strerror(-r));
    }

    sd_notify(0, "READY=1\nSTATUS=powercapd enforcing power cap");
    r = sd_event_loop(st.event);
    sd_event_unref(st.event);
    sd_bus_unref(st.bus);
    return r < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}

static int run_check(void)
{
    pc_paths p;
    pc_paths_init(&p);
    char *report = pc_diag_report(&p, "n/a (daemon; no display)");
    if (report == NULL) {
        fprintf(stderr, "powercapd --check: out of memory\n");
        return EXIT_FAILURE;
    }
    fputs(report, stdout);
    free(report);
    return EXIT_SUCCESS;
}

static int run_reapply(void)
{
    app_state st;
    memset(&st, 0, sizeof(st));
    pc_paths_init(&st.paths);
    pc_power_sample_init(&st.power);
    int64_t limit_uw = 0;
    int64_t pl4 = 0;
    int64_t spl1 = 0;
    int64_t spl2 = 0;
    /* F1: both loaders share one strict validator, so zones_ok is the
     * record-validity verdict for both; both results are checked below */
    (void)pc_state_load(&st.paths, &limit_uw, &pl4, &spl1, &spl2);
    int pn = 0;
    bool zones_ok = pc_state_load_zones(&st.paths, &limit_uw, &pl4, st.stocks, PC_RAPL_MAX_ZONES, &pn);
    /* R4-03 + F1: check the load result; a corrupt file must not trigger writes */
    {
        char spath[PC_PATH_MAX];
        bool present = pc_state_file(&st.paths, spath, sizeof(spath)) != NULL &&
                       pc_path_exists(spath);
        if (present && !zones_ok) {
            fprintf(stderr, "powercapd --reapply: state file corrupt; refusing to apply\n");
            return EXIT_SUCCESS;
        }
    }
    st.stock_n = pn;
    st.stocks_per_zone = st.stock_n > 0;
    /* F2: seed the known-required identity inventory from the persisted
     * per-zone snapshots exactly like daemon startup, so a temporarily absent
     * backend is detected and reported degraded instead of silently shrinking
     * the required set (standalone CLI must match run_daemon) */
    for (int i = 0; i < st.stock_n && st.known_req_n < PC_RAPL_MAX_ZONES; i++) {
        bool seen = false;
        for (int k = 0; k < st.known_req_n; k++) {
            if (strcmp(st.known_req[k], st.stocks[i].id) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            pc_copy(st.known_req[st.known_req_n], PC_NAME_MAX, st.stocks[i].id);
            st.known_req_n++;
        }
    }
    if (limit_uw <= 0) {
        return EXIT_SUCCESS;
    }
    st.current_limit_w = (double)limit_uw / 1000000.0;
    st.have_limit = true;
    st.stock_pl1_uw = spl1;
    st.stock_pl2_uw = spl2;
    for (int i = 0; i < st.stock_n; i++) {
        if (st.stocks[i].pl1_uw > st.stock_pl1_uw) {
            st.stock_pl1_uw = st.stocks[i].pl1_uw;
        }
        if (st.stocks[i].pl2_uw > st.stock_pl2_uw) {
            st.stock_pl2_uw = st.stocks[i].pl2_uw;
        }
    }
    if (pl4 > 0) {
        st.orig_pl4_uw = pl4;
    } else {
        pc_rapl_zone zcap;
        if (pc_rapl_capture_stock_pl4(&st.paths, &zcap, &st.orig_pl4_uw)) {
            pc_state_save_zones(&st.paths, limit_uw, st.orig_pl4_uw, st.stocks, st.stock_n);
        }
    }
    return reapply_limit(&st, true) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--check") == 0) {
        return run_check();
    }
    if (argc > 1 && strcmp(argv[1], "--reapply") == 0) {
        return run_reapply();
    }
    if (argc > 1 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        printf("powercapd [--check | --reapply]\n");
        return EXIT_SUCCESS;
    }
    return run_daemon();
}
