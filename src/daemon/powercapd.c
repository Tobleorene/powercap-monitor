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
    bool have_limit;
    bool drift_seen;
    sd_event_source *watchdog;
    uint64_t prev_energy_uj;
    double prev_energy_ts;
    bool power_primed;
    double power_w;
} app_state;

static void update_power_sample(app_state *st, const pc_rapl_system *sys)
{
    if (sys == NULL || sys->count <= 0) {
        return;
    }
    const pc_rapl_zone *z = &sys->zones[sys->energy_idx >= 0 ? sys->energy_idx : 0];
    if (!z->has_energy) {
        return;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double now_s = (double)now.tv_sec + (double)now.tv_nsec / 1e9;
    if (st->power_primed) {
        double w = pc_energy_power_w(st->prev_energy_uj, z->energy_uj, z->max_energy_range_uj,
                                     now_s - st->prev_energy_ts);
        if (w >= 0.0) {
            st->power_w = w;
        }
    }
    st->prev_energy_uj = z->energy_uj;
    st->prev_energy_ts = now_s;
    st->power_primed = true;
}

static bool system_has_control_zone(const pc_rapl_system *sys)
{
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

/* scan and stamp persisted stock PL1/PL2 so bounds never shrink after a restart */
static int scan_with_stock(app_state *st, pc_rapl_system *sys)
{
    int n = pc_rapl_scan(&st->paths, sys);
    for (int i = 0; i < n; i++) {
        sys->zones[i].stock_pl1_uw = st->stock_pl1_uw;
        sys->zones[i].stock_pl2_uw = st->stock_pl2_uw;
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
    int64_t applied = 0;
    int preserved = 0;
    int64_t ceiling_uw = (int64_t)(st->current_limit_w * 1000000.0);
    if (!pc_rapl_enforce_ceiling(&st->paths, &st->rapl, ceiling_uw, &applied, &preserved)) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        fprintf(stderr, "powercapd: enforce failed (%s); firmware lock or unknown bounds\n", backend);
        return -EIO;
    }
    st->last_applied_uw = applied;
    if (preserved > 0) {
        fprintf(stderr, "powercapd: external protective limit detected on %d zone(s); preserving lower limit\n",
                preserved);
    }
    if (!pc_state_save(&st->paths, applied, st->orig_pl4_uw, st->stock_pl1_uw, st->stock_pl2_uw)) {
        fprintf(stderr, "powercapd: enforced %.1f W but failed to persist state\n",
                (double)applied / 1000000.0);
    }
    if (announce) {
        char backend[160];
        pc_rapl_backend_summary(&st->rapl, backend, sizeof(backend));
        fprintf(stderr, "powercapd: enforced cap %.1f W (ceiling) on control zones [%s] (PL4 preserved at %.1f W)\n",
                (double)applied / 1000000.0, backend, (double)st->orig_pl4_uw / 1000000.0);
    }
    return 0;
}

static int watchdog_cb(sd_event_source *s, uint64_t usec, void *userdata)
{
    app_state *st = userdata;
    if (st->have_limit) {
        pc_rapl_system sys;
        bool drifted = st->last_applied_uw == 0;
        if (st->last_applied_uw > 0 && scan_with_stock(st, &sys) > 0) {
            drifted = pc_rapl_check_drift(&st->paths, &sys, st->last_applied_uw);
            if (drifted) {
                fprintf(stderr, "powercapd: watchdog detected external override (EC/thermald drift)\n");
            }
            update_power_sample(st, &sys);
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
    int64_t applied = 0;
    if (!pc_rapl_apply_cap(&st->paths, &st->rapl, watts, &applied)) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "firmware locked the power cap (read-back mismatch)");
    }
    st->last_applied_uw = applied;
    st->current_limit_w = (double)applied / 1000000.0;
    st->have_limit = true;
    if (!pc_state_save(&st->paths, applied, st->orig_pl4_uw, st->stock_pl1_uw, st->stock_pl2_uw)) {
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
    if (st->stock_pl1_uw <= 0 || st->stock_pl2_uw <= 0) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.NoStock",
                                          "stock PL1/PL2 unknown; cannot restore");
    }
    if (!pc_rapl_restore_stock(&st->paths, &st->rapl, st->stock_pl1_uw, st->stock_pl2_uw)) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "firmware locked the stock restore (read-back mismatch)");
    }
    st->have_limit = false;
    st->current_limit_w = 0.0;
    st->last_applied_uw = 0;
    if (!pc_state_save(&st->paths, 0, st->orig_pl4_uw, st->stock_pl1_uw, st->stock_pl2_uw)) {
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
            bool clamped = (z->pl1_uw != st->stock_pl1_uw && z->stock_pl1_uw > 0) ||
                           (z->pl2_uw != st->stock_pl2_uw && z->stock_pl2_uw > 0);
            fprintf(stderr, "powercapd:   zone %s: PL1=%.1f W PL2=%.1f W%s\n",
                    z->dir, (double)z->pl1_uw / 1000000.0, (double)z->pl2_uw / 1000000.0,
                    clamped ? " (clamped to zone bounds)" : "");
        }
    }
    return sd_bus_reply_method_return(m, NULL);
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

static int verify_rank(pc_rapl_verify v)
{
    switch (v) {
    case PC_RAPL_VERIFY_DRIFT_DETECTED:
        return 4;
    case PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE:
        return 3;
    case PC_RAPL_VERIFY_READ_ONLY:
        return 2;
    case PC_RAPL_VERIFY_APPLIED:
        return 1;
    case PC_RAPL_VERIFY_NONE:
    default:
        return 0;
    }
}

static int method_get_status(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    pc_rapl_system fresh;
    const pc_rapl_system *sys = &fresh;
    if (scan_with_stock(st, &fresh) <= 0) {
        sys = &st->rapl;
    }
    update_power_sample(st, sys);
    bool have_zone = sys->count > 0;
    const pc_rapl_zone *z = have_zone ? &sys->zones[sys->energy_idx >= 0 ? sys->energy_idx : 0] : NULL;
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
    char backend[160];
    char zonestat[512];
    size_t zl = 0;
    pc_rapl_backend_summary(sys, backend, sizeof(backend));
    zonestat[0] = '\0';
    int worst_rank = 0;
    pc_rapl_verify worst = PC_RAPL_VERIFY_NONE;
    bool any_enforced = false;
    for (int i = 0; i < sys->count; i++) {
        const char *slash = strrchr(sys->zones[i].dir, '/');
        const char *base = slash != NULL ? slash + 1 : sys->zones[i].dir;
        if (zl > 0) {
            append_bounded(zonestat, sizeof(zonestat), &zl, ",");
        }
        append_bounded(zonestat, sizeof(zonestat), &zl, base);
        append_bounded(zonestat, sizeof(zonestat), &zl, ":");
        append_bounded(zonestat, sizeof(zonestat), &zl,
                       pc_rapl_verify_str(sys->zones[i].verify));
        int rank = verify_rank(sys->zones[i].verify);
        if (rank > worst_rank) {
            worst_rank = rank;
            worst = sys->zones[i].verify;
        }
        if (sys->zones[i].verify == PC_RAPL_VERIFY_APPLIED) {
            any_enforced = true;
        }
        (void)any_enforced;
    }
    if (st->drift_seen) {
        worst = PC_RAPL_VERIFY_DRIFT_DETECTED;
    }
    int required = 0;
    int verified = 0;
    for (int i = 0; i < sys->count; i++) {
        const pc_rapl_zone *zz = &sys->zones[i];
        if (!zz->names_ok || zz->idx_long < 0 || zz->idx_short < 0) {
            continue;
        }
        required++;
        if (zz->verify == PC_RAPL_VERIFY_APPLIED || zz->verify == PC_RAPL_VERIFY_EXTERNAL_LIMIT) {
            if (st->last_applied_uw <= 0 ||
                llabs(zz->pl1_uw - st->last_applied_uw) <= PC_READBACK_TOLERANCE_UW ||
                zz->verify == PC_RAPL_VERIFY_EXTERNAL_LIMIT) {
                verified++;
            }
        }
    }
    bool enforcing = st->have_limit && required > 0 && verified == required;
    snprintf(num, sizeof(num), "%.2f", st->current_limit_w);
    append_str_prop(reply, "LimitWatts", num);
    append_str_prop(reply, "RequestedWatts", num);
    snprintf(num, sizeof(num), "%.2f", (double)st->last_applied_uw / 1000000.0);
    append_str_prop(reply, "EffectiveWatts", num);
    append_double_prop(reply, "PowerWatts", st->power_w);
    char zbuf[32];
    snprintf(zbuf, sizeof(zbuf), "%d", verified);
    append_str_prop(reply, "VerifiedZones", zbuf);
    snprintf(zbuf, sizeof(zbuf), "%d", required);
    append_str_prop(reply, "RequiredZones", zbuf);
    append_bool_prop(reply, "Partial", st->have_limit && required > 0 && verified < required);
    append_bool_prop(reply, "Enforcing", enforcing);
    append_str_prop(reply, "Mode", have_zone && system_has_control_zone(sys) ? "full" : "read-only");
    append_str_prop(reply, "Backend", backend);
    append_str_prop(reply, "Verify", pc_rapl_verify_str(worst));
    append_str_prop(reply, "ZoneStatus", zonestat);
    if (have_zone && z != NULL) {
        snprintf(num, sizeof(num), "%.2f", (double)z->pl1_uw / 1000000.0);
        append_str_prop(reply, "PL1Watts", num);
        snprintf(num, sizeof(num), "%.2f", (double)z->pl2_uw / 1000000.0);
        append_str_prop(reply, "PL2Watts", num);
        snprintf(num, sizeof(num), "%.2f", (double)z->pl4_uw / 1000000.0);
        append_str_prop(reply, "PL4WattsPreserved", num);
        int64_t smn = 0;
        int64_t smx = 0;
        if (pc_rapl_system_bounds(sys, &smn, &smx)) {
            append_double_prop(reply, "MinWatts", (double)smn / 1000000.0);
            append_double_prop(reply, "MaxWatts", (double)smx / 1000000.0);
        } else {
            append_double_prop(reply, "MinWatts", 0.0);
            append_double_prop(reply, "MaxWatts", 0.0);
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
    SD_BUS_METHOD("RestoreStock", NULL, NULL, method_restore_stock, SD_BUS_VTABLE_UNPRIVILEGED),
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
    if (sd_bus_message_read(m, "b", &going_to_sleep) >= 0 && !going_to_sleep && st->have_limit) {
        reapply_limit(st, true);
    }
    return 0;
}

static int run_daemon(void)
{
    app_state st;
    memset(&st, 0, sizeof(st));
    pc_paths_init(&st.paths);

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
    bool loaded = pc_state_load(&st.paths, &limit_uw, &pl4, &spl1, &spl2);
    if (loaded && limit_uw > 0) {
        st.current_limit_w = (double)limit_uw / 1000000.0;
        st.have_limit = true;
    }
    if (pc_rapl_scan(&st.paths, &st.rapl) > 0) {
        /* Persist stock PL1/PL2 bounds: take the max of persisted and currently
         * observed sane values, so a restart after a low cap (PL1/PL2 = 25 W)
         * never shrinks MaxWatts below the real stock ceiling. */
        int64_t cur1 = 0;
        int64_t cur2 = 0;
        if (st.rapl.energy_idx >= 0) {
            cur1 = st.rapl.zones[st.rapl.energy_idx].pl1_uw;
            cur2 = st.rapl.zones[st.rapl.energy_idx].pl2_uw;
        }
        if (sane_uw(cur1) && cur1 > spl1) {
            spl1 = cur1;
        }
        if (sane_uw(cur2) && cur2 > spl2) {
            spl2 = cur2;
        }
        st.stock_pl1_uw = spl1;
        st.stock_pl2_uw = spl2;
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
    if (pc_rapl_scan(&st.paths, &st.rapl) > 0) {
        scan_with_stock(&st, &st.rapl);
        if (limit_uw > 0) {
            (void)pc_state_save(&st.paths, limit_uw, st.orig_pl4_uw, st.stock_pl1_uw, st.stock_pl2_uw);
        }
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
    int64_t limit_uw = 0;
    int64_t pl4 = 0;
    int64_t spl1 = 0;
    int64_t spl2 = 0;
    if (!pc_state_load(&st.paths, &limit_uw, &pl4, &spl1, &spl2) || limit_uw <= 0) {
        return EXIT_SUCCESS;
    }
    st.current_limit_w = (double)limit_uw / 1000000.0;
    st.have_limit = true;
    st.stock_pl1_uw = spl1;
    st.stock_pl2_uw = spl2;
    if (pl4 > 0) {
        st.orig_pl4_uw = pl4;
    } else {
        pc_rapl_zone zcap;
        if (pc_rapl_capture_stock_pl4(&st.paths, &zcap, &st.orig_pl4_uw)) {
            pc_state_save(&st.paths, limit_uw, st.orig_pl4_uw, st.stock_pl1_uw, st.stock_pl2_uw);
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
