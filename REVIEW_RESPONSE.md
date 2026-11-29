# REVIEW_RESPONSE.md — independent peer-review response for powercap-monitor

Scope: `Tobleorene/powercap-monitor` @ `main`. All quotes are verbatim from disk
(file:line as noted). Fixes were applied, re-gated locally, pushed, and re-verified
by CI (see "Gate results" at the end).

---

## Part 1 — The five external concerns

### 1. `CAP_SYS_ADMIN` & systemd sandboxing — FIXED (capability removed)

**Before** — `data/powercapd.service:31`:
```ini
CapabilityBoundingSet=CAP_DAC_OVERRIDE CAP_FOWNER CAP_SYS_ADMIN
```
`ProtectHome=yes` was already present (`data/powercapd.service:18`).

**Why `CAP_SYS_ADMIN` was not required.** The daemon's entire syscall surface is:
(1) `open/write` on `/sys/class/powercap/...` and `/sys/devices/system/cpu/...`
as uid 0 — plain DAC, no capability needed; (2) `chmod 0444` on `energy_uj` —
`CAP_FOWNER`; (3) `rename/fsync` in `/var/lib/powercapd` — `CAP_DAC_OVERRIDE`;
(4) `sd-bus`, `sd-event`, `timerfd` — no capabilities. Nothing mounts, namespaces,
loads modules or touches `/proc/sysrq` — so `CAP_SYS_ADMIN` was pure over-privilege.

**After** — `data/powercapd.service:31`:
```ini
CapabilityBoundingSet=CAP_DAC_OVERRIDE CAP_FOWNER
```
All other hardening (`NoNewPrivileges`, `ProtectSystem=strict`, `ProtectHome=yes`,
`PrivateTmp`, `MemoryDenyWriteExecute`, `LockPersonality`, `RestrictRealtime`,
`SystemCallFilter=@system-service`, `ReadWritePaths=/sys/class/powercap
/sys/devices/system/cpu /var/lib/powercapd`) is unchanged.

### 2. Libadwaita layout & GObject discipline — FIXED

**Before** — `src/gui/window.c` packed an `AdwHeaderBar` into a bare `GtkBox`
(lines 137–141 before patch) and used `G_DEFINE_TYPE` (line 47 before) with **no
`dispose`**, so the `g_timeout_add` telemetry source (line 247 before) outlived
the window — a use-after-free on close. CSS hardcoded a hex color
(`src/gui/main.c:16` before: `".pc-badge.critical { color: #e01b24; }"`).

**After**:
- `src/gui/window.c:49` — `G_DEFINE_FINAL_TYPE(PowercapWindow, powercap_window, ADW_TYPE_APPLICATION_WINDOW)`
  matching the header's `G_DECLARE_FINAL_TYPE` (`src/gui/window.h:9`).
- Modern layout (`src/gui/window.c:166–182`):
```c
AdwToolbarView *toolbar = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
...
adw_toolbar_view_add_top_bar(toolbar, GTK_WIDGET(self->banner));   /* AdwBanner as top bar */
adw_toolbar_view_add_top_bar(toolbar, GTK_WIDGET(header));          /* AdwHeaderBar */
AdwClamp *clamp = ADW_CLAMP(g_object_new(ADW_TYPE_CLAMP, "child", GTK_WIDGET(self->toasts), NULL));
adw_toolbar_view_set_content(toolbar, GTK_WIDGET(clamp));
adw_application_window_set_content(ADW_APPLICATION_WINDOW(self), GTK_WIDGET(toolbar));
```
- Teardown (`src/gui/window.c:123–138`): `powercap_window_dispose` removes the
  timeout source (`g_source_remove`), cancels the `GCancellable`
  (`g_cancellable_cancel` + `g_clear_object`), and clears the D-Bus connection
  (`g_clear_object(&self->bus)`), then chains up.
- Numeric styling: badges get the GTK `numeric` (tabular-nums) class
  (`src/gui/window.c:205,238,254,...`) and the only custom color now uses the
  theme variable: `src/gui/main.c:16` → `".pc-badge.critical { color: @error_color; }"`
  — no hardcoded hex, Dark/High-Contrast safe.
- Autonomy: all heap state is either owned struct fields cleared in `dispose`, or
  `GTask` task-data freed by its own `GDestroyNotify`; no floating refs are sunk
  manually, no global widget pointers.

### 3. Polkit over sd-bus — subject already correct; blocking FIXED

**Subject type (was already correct)** — `src/daemon/powercapd.c:134` (after patch;
was line 84 before): the `CheckAuthorization` subject is built as
`"system-bus-name"` with `{"name": <unique bus name>}` — immune to PID-reuse races,
not `unix-process`. This is deliberate and stays.

**Before** — the check was a **synchronous** call inside the method handler
(before, line 135: `r = sd_bus_call(bus, call, 5 * 1000 * 1000ULL, NULL, &reply);`),
blocking the `sd_event` loop for up to 5 s while `polkitd` answered.

**After** — `src/daemon/powercapd.c:122–176`: `check_polkit_async()` builds the same
message and issues it with
```c
r = sd_bus_call_async(bus, &ar->slot, call, 5 * 1000 * 1000ULL, auth_done, ar, NULL);
```
(`powercapd.c:174`). `auth_done` (`powercapd.c:109`) reads the `"b"` verdict and
calls `reply_set_limit()` on the original (ref-counted) message, then frees the
`auth_request`. `method_set_limit` (`powercapd.c:~200`) returns `0` (reply later)
when the async call was queued; if polkitd is unreachable it falls back to a
synchronous `sender_is_root()` uid check (local, non-blocking) and replies inline.
Read methods (`GetStatus`/`GetBounds`) no longer call Polkit at all —
`io.github.powercap.daemon.read-status` is `allow_any=yes` in
`data/io.github.powercap.Daemon.policy`, so no round-trip is needed and the read
path can never block.

### 4. PL4 invariant & sleep/resume — VERIFIED, resume latency improved

**PL1/PL2-only write** — `src/core/pc_rapl.c:173–190` (`pc_rapl_apply_cap`):
```c
bool ok = write_constraint(z->dir, z->idx_long, "power_limit_uw", clamped);          /* PL1 */
ok = write_constraint(z->dir, z->idx_short, "power_limit_uw", clamped) && ok;         /* PL2 */
```
`idx_peak` (PL4, `constraint_2`) is only ever **read** (`pc_rapl.c:123–126`,
`constraint_index_for(z->dir, "peak_power")` at line 98). `orig_pl4_uw` is captured
once at boot by `pc_rapl_capture_stock_pl4` (`pc_rapl.c:161`) and persisted to
`/var/lib/powercapd/limit.conf`; it is used for **diagnostics and the regression
invariant** (`pc_diag.c` prints "PL4 … preserved"; `tests/test_matrix.c`
asserts `constraint_2` is byte-identical after a 25 W apply, at stock 150 W and
180 W). It is never written back — PL4 is left at stock, which is the whole point
(never clamp PL4, or the PCU latches 400 MHz).

**Sleep/resume** — two layers, deliberate: (a) `/lib/systemd/system-sleep/powercapd-resume`
(`data/powercapd-resume:6–7`) runs `powercapd --reapply` on `post` — chosen because
systemd guarantees the hook executes around suspend **even if the daemon crashed**;
(b) the daemon's own 15 s `timerfd` watchdog re-applies against BIOS/EC drift. New in
this patch: the daemon also subscribes to `org.freedesktop.login1.Manager.PrepareForSleep`
over sd-bus (`src/daemon/powercapd.c:390,467`) and re-applies immediately on resume
(`going_to_sleep == false`), so resume no longer waits up to 15 s. If login1 is
absent the watchdog still covers it (logged, non-fatal).

### 5. Async telemetry: overlap guard, cancellation, thread safety — FIXED

**Before** — `src/gui/telemetry.c` had no `in_flight` guard and ignored the
cancellable (`(void)cancellable;` at old line 29); `window.c` added a `g_timeout_add`
with no removal on close.

**After**:
- Overlap guard — `src/gui/window.c:107–115`:
```c
if (self->telemetry_in_flight) {
    return G_SOURCE_CONTINUE;
}
self->telemetry_in_flight = TRUE;
powercap_telemetry_async(&self->paths, self, self->cancellable, ...);
```
cleared in the completion callback via `powercap_window_telemetry_finished()`
(`window.c:118–121`).
- Cancellation/lifetime — `window.c:123–138` (`dispose`): `g_source_remove` +
  `g_cancellable_cancel` + `g_clear_object`. `telemetry.c` checks
  `g_cancellable_is_cancelled()` before and after the work and in the done callback
  (`telemetry.c:33–37, 90–97`); when cancelled, the callback frees the result and
  **never touches `self`**, so closing the window mid-poll cannot use-after-free.
- Thread safety — the `GTask` worker (`telemetry.c:25–93`) calls only
  `libpowercap_core` (pure C, no GTK) and `g_task_return_pointer`; every
  `gtk_*`/`adw_*` call happens in `telemetry_done`/the tick callback on the main
  thread (GTask was created with the default main context).

---

## Part 2 — module walkthrough

### `src/core/` — `libpowercap_core.a` (dependency-free C11; all hardware logic)
| File | Purpose | Key functions & invariants |
|---|---|---|
| `pc_core.h` | Public API + `pc_paths` (env-overridable roots) | `PC_ENV_SYSFS_ROOT`/`POWERCAP_SYSFS_ROOT` injection — every test runs on a fake tree |
| `pc_util.c` | Strict parsing, bounded IO, atomic writes | `pc_parse_i64/u64/double` reject empty/garbage/overflow/trailing junk; `pc_atomic_write` = tmp+`fsync`+`rename`+dir-`fsync`; `pc_join`/`pc_copy` bounds-checked (no format-truncation) |
| `pc_discover.c` | CPU policies, hwmon sensors, PCI dGPU scan | `pc_cpu_policies`, `pc_thermal_package_temp` (Package-id/Tctl/Tdie preference), `pc_gpu_discover` (vendor 0x10de/0x1002, class 0x03xxxx), `pc_gpu_d3cold_state` — reads `power/runtime_status`, returns D3COLD **without reading power rails** |
| `pc_rapl.c` | RAPL zone discovery + PL1/PL2 writes | `pc_rapl_apply_cap` writes **only** `constraint_0/1`, clamped to `[min,max]_power_uw`; `constraint_2` (PL4) never written — the anti-400 MHz invariant; `pc_rapl_capture_stock_pl4` records stock PL4 |
| `pc_energy.c` | Package wattage from energy counters | `pc_energy_power_w` handles 64-bit wraparound (`cur<prev` → add `max_energy_range_uj`), rejects `dt<=0` |
| `pc_state.c` | `/var/lib/powercapd/limit.conf` persistence | `pc_state_save` atomic 0644 root-owned; `pc_state_load` strict `key=value`; `pc_capability_mode` = read-only when no writable RAPL zone (AMD/firmware-locked) |
| `pc_diag.c` | `--check`/`--self-test` Markdown report | `pc_diag_report` — backend string, mode, PL1/PL2/PL4, temps, GPUs/D3cold, persisted state |

### `src/daemon/powercapd.c` — root daemon (sd-event + sd-bus)
- `run_daemon`: sd_event loop, system bus, vtable `io.github.powercap.Daemon`
  (`SetLimitWatts`/`GetStatus`/`GetBounds`), 15 s timerfd watchdog, login1
  `PrepareForSleep` resume re-apply, one-shot GNOME power-profile call at boot.
- `check_polkit_async`/`auth_done`: **async** Polkit `CheckAuthorization` with
  `system-bus-name` subject; sync root-uid fallback only when polkitd is absent.
- `reapply_limit`/`pc_rapl_apply_cap`: enforces the cap on PL1/PL2 only and persists it.
- `--check` prints the diagnostic report without mutating anything; `--reapply` is
  the one-shot used by the system-sleep hook.

### `src/gui/` — GTK4/Libadwaita Wayland client
| File | Purpose | Key points |
|---|---|---|
| `main.c` | `AdwApplication` id `io.github.powercap.Monitor`, `--self-test`/`--version`, CSS | theme-variable CSS only (`@error_color`), GTK `numeric` class on readouts |
| `window.c/.h` | Main window | `AdwToolbarView`+`AdwClamp`+`AdwHeaderBar`+`AdwBanner`; `G_DEFINE_FINAL_TYPE`+`dispose`; `GtkScale` bounded by discovered hardware min/max; presets 25/35/45/65/Stock; async D-Bus Apply; in-flight-guarded 1.5 s telemetry |
| `telemetry.c/.h` | `GTask` worker reading core lib off-thread | zero GTK calls in worker; cancellable checked before/after work; done callback on main thread |
| `selftest.c/.h` | `powercap-gui --self-test` | reports `Display Backend` via `GDK_IS_WAYLAND_DISPLAY`/`GDK_IS_X11_DISPLAY`, warns if `WAYLAND_DISPLAY` set but GDK fell back to X11; D-Bus/Polkit health + core diag |

### `debian/` — native packaging
| File | Purpose |
|---|---|
| `control` | source+binary stanzas; Build-Depends meson/ninja/libsystemd-dev/libgtk-4-dev/libadwaita-1-dev; Depends `polkitd, pkexec` (not obsolete `policykit-1`), `dbus`, `systemd` |
| `rules` | `dh --buildsystem=meson` |
| `postinst`/`prerm`/`postrm` | deb-systemd-helper enable/start `powercapd`, desktop/icon caches, purge `/var/lib/powercapd` |
| `changelog`, `copyright` (MIT), `source/format`, `manpages` + `powercapd.1`/`powercap-gui.1`, `control.pkg` | metadata, docs, rootless `dpkg-deb` fallback control |

### `data/` — runtime assets
`powercapd.service` (hardened unit, `CapabilityBoundingSet=CAP_DAC_OVERRIDE CAP_FOWNER`),
`powercapd-resume` (system-sleep hook → `--reapply`), D-Bus policy conf,
Polkit policy (`set-limit`: `allow_active=yes`, `allow_inactive/any=no`),
`io.github.powercap.Monitor.desktop` (matching `StartupWMClass`), metainfo, SVG icon, meson install rules.

---

## Gate results (after fixes)

Local (sandbox): strict gcc `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -Wshadow
-Wconversion -Wformat=2 -fstack-protector-strong -D_FORTIFY_SOURCE=2` clean;
`gcc -fanalyzer` clean; `meson test` **Ok: 2, Fail: 0** (unit-core 64, hw-matrix 100);
ASan+UBSan+leak-check runs of both suites **OK (0 errors, 0 leaks)**;
`sh -n`/`bash -n` on all shell scripts OK; XML/YAML validation OK.
CI run 46300624035 (ubuntu-24.04, after these fixes): **completed/success**, all steps
`success` — https://github.com/Tobleorene/powercap-monitor/actions/runs/46300624035
(strict -Werror compile of core+daemon+gui, meson tests, ASan+UBSan, Valgrind
leak-check=full, cppcheck, clang-tidy, shellcheck, direct-X11-free Wayland gate,
headless weston UI test under G_DEBUG=fatal-criticals, desktop-file-validate,
appstreamcli, dpkg-buildpackage, lintian --fail-on error, apt install/purge smoke).
