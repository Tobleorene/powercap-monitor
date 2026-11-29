#define _GNU_SOURCE

#include "pc_core.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <systemd/sd-daemon.h>
#include <unistd.h>

#define PC_DBUS_PATH "/io/github/powercap/Daemon"
#define PC_DBUS_IFACE "io.github.powercap.Daemon"
#define PC_ACTION_SET_LIMIT "io.github.powercap.daemon.set-limit"
#define PC_ACTION_READ "io.github.powercap.daemon.read-status"
#define PC_WATCHDOG_INTERVAL_US (15ULL * 1000ULL * 1000ULL)

typedef struct {
    sd_event *event;
    sd_bus *bus;
    pc_paths paths;
    pc_rapl_zone zone;
    double current_limit_w;
    int64_t orig_pl4_uw;
    bool have_limit;
    sd_event_source *watchdog;
} app_state;

static int reapply_limit(app_state *st)
{
    pc_rapl_zone z;
    if (!pc_rapl_find_package(&st->paths, &z)) {
        fprintf(stderr, "powercapd: no RAPL package zone; running read-only\n");
        return 0;
    }
    if (!z.writable) {
        fprintf(stderr, "powercapd: RAPL zone not writable (firmware lock); read-only\n");
        return 0;
    }
    int64_t applied = 0;
    if (!pc_rapl_apply_cap(&st->paths, &z, st->current_limit_w, &applied)) {
        fprintf(stderr, "powercapd: apply_cap failed\n");
        return -EIO;
    }
    st->zone = z;
    st->have_limit = true;
    pc_state_save(&st->paths, applied, st->orig_pl4_uw);
    fprintf(stderr, "powercapd: enforced %.1f W on PL1/PL2 (PL4 preserved at %.1f W)\n",
            (double)applied / 1000000.0, (double)st->orig_pl4_uw / 1000000.0);
    return 0;
}

static int watchdog_cb(sd_event_source *s, uint64_t usec, void *userdata)
{
    (void)s;
    (void)usec;
    app_state *st = userdata;
    reapply_limit(st);
    return 0;
}

typedef struct {
    app_state *st;
    sd_bus_message *m;
    sd_bus_slot *slot;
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
    pc_rapl_zone z;
    if (!pc_rapl_find_package(&st->paths, &z)) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.NoRapl",
                                          "no RAPL package zone on this machine");
    }
    if (!z.writable) {
        return sd_bus_reply_method_errorf(m, "io.github.powercap.Error.Locked",
                                          "firmware locked the power cap (read-only)");
    }
    st->current_limit_w = watts;
    int64_t applied = 0;
    if (!pc_rapl_apply_cap(&st->paths, &z, watts, &applied)) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_FAILED, "write to sysfs failed");
    }
    st->zone = z;
    st->have_limit = true;
    pc_state_save(&st->paths, applied, st->orig_pl4_uw);
    return sd_bus_reply_method_return(m, NULL);
}

static int auth_done(sd_bus_message *reply, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    auth_request *ar = userdata;
    bool allowed = false;
    if (reply != NULL) {
        sd_bus_message_read(reply, "b", &allowed);
    }
    reply_set_limit(ar->st, ar->m, ar->watts, allowed);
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
    r = sd_bus_message_open_container(call, '(', "sa{sv}sa{ss}us");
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
        r = sd_bus_message_append(call, "s", action_id);
    }
    if (r >= 0) {
        r = sd_bus_message_open_container(call, 'a', "{ss}");
    }
    if (r >= 0) {
        sd_bus_message_close_container(call);
        r = sd_bus_message_append(call, "u", 0);
    }
    if (r >= 0) {
        r = sd_bus_message_append(call, "s", "");
    }
    if (r >= 0) {
        r = sd_bus_message_close_container(call);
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
    return 0;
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

static int method_get_status(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    pc_rapl_zone z;
    bool have_zone = pc_rapl_find_package(&st->paths, &z);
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
    snprintf(num, sizeof(num), "%.2f", st->current_limit_w);
    append_str_prop(reply, "LimitWatts", num);
    append_bool_prop(reply, "Enforcing", st->have_limit && have_zone && z.writable);
    append_str_prop(reply, "Mode", have_zone && z.writable ? "full" : "read-only");
    if (have_zone) {
        snprintf(num, sizeof(num), "%.2f", (double)z.pl1_uw / 1000000.0);
        append_str_prop(reply, "PL1Watts", num);
        snprintf(num, sizeof(num), "%.2f", (double)z.pl2_uw / 1000000.0);
        append_str_prop(reply, "PL2Watts", num);
        snprintf(num, sizeof(num), "%.2f", (double)z.pl4_uw / 1000000.0);
        append_str_prop(reply, "PL4WattsPreserved", num);
        append_double_prop(reply, "MinWatts", pc_rapl_min_watts(&z));
        append_double_prop(reply, "MaxWatts", pc_rapl_max_watts(&z));
    }
    sd_bus_message_close_container(reply);
    r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r >= 0 ? 1 : r;
}

static int method_get_bounds(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    pc_rapl_zone z;
    if (!pc_rapl_find_package(&st->paths, &z)) {
        return sd_bus_error_setf(ret_error, "io.github.powercap.Error.NoRapl", "no RAPL zone");
    }
    return sd_bus_reply_method_return(m, "dd", pc_rapl_min_watts(&z), pc_rapl_max_watts(&z));
}

static const sd_bus_vtable daemon_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("SetLimitWatts", "d", NULL, method_set_limit, SD_BUS_VTABLE_UNPRIVILEGED),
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
    pc_cpu_set_no_turbo(&st->paths, true);
    pc_cpu_set_hwp_dynamic_boost(&st->paths, true);
    pc_cpu_set_governor(&st->paths, "powersave");
    pc_cpu_set_epp(&st->paths, "balance_performance");
    pc_cpu_apply_min_floor(&st->paths, PC_MIN_FREQ_FLOOR_KHZ);

    pc_rapl_zone z;
    if (pc_rapl_find_package(&st->paths, &z)) {
        char path[PC_PATH_MAX + 32];
        if (pc_join(path, sizeof(path), z.dir, "energy_uj") == 0) {
            chmod(path, 0444);
        }
        if (pc_join(path, sizeof(path), z.dir, "max_energy_range_uj") == 0) {
            chmod(path, 0444);
        }
    }
}

static int sleep_signal_cb(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    app_state *st = userdata;
    int going_to_sleep = 0;
    if (sd_bus_message_read(m, "b", &going_to_sleep) >= 0 && !going_to_sleep) {
        reapply_limit(st);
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

    startup_tuning(&st);
    set_gnome_power_profile(st.bus, "performance");

    int64_t limit_uw = 0;
    int64_t pl4 = 0;
    if (pc_state_load(&st.paths, &limit_uw, &pl4) && limit_uw > 0) {
        st.current_limit_w = (double)limit_uw / 1000000.0;
        st.have_limit = true;
    } else {
        pc_rapl_zone z;
        if (pc_rapl_find_package(&st.paths, &z)) {
            st.current_limit_w = (double)z.pl1_uw / 1000000.0;
            st.have_limit = true;
        }
    }
    if (pc_rapl_capture_stock_pl4(&st.paths, &st.zone, &st.orig_pl4_uw)) {
        if (pl4 <= 0) {
            pc_state_save(&st.paths, limit_uw, st.orig_pl4_uw);
        }
    }
    if (st.have_limit) {
        reapply_limit(&st);
    }

    uint64_t now = 0;
    sd_event_now(st.event, CLOCK_BOOTTIME, &now);
    r = sd_event_add_time(st.event, &st.watchdog, CLOCK_BOOTTIME,
                          now + PC_WATCHDOG_INTERVAL_US, PC_WATCHDOG_INTERVAL_US,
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
    if (!pc_state_load(&st.paths, &limit_uw, &pl4) || limit_uw <= 0) {
        return EXIT_SUCCESS;
    }
    st.current_limit_w = (double)limit_uw / 1000000.0;
    st.orig_pl4_uw = pl4 > 0 ? pl4 : 0;
    pc_rapl_zone z;
    if (pc_rapl_capture_stock_pl4(&st.paths, &z, &st.orig_pl4_uw)) {
        pc_state_save(&st.paths, limit_uw, st.orig_pl4_uw);
    }
    return reapply_limit(&st) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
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
