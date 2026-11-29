# ARCHITECTURE

```
┌────────────────────────────┐  system bus   ┌──────────────────────────────┐
│ powercap-gui (GTK4/Adw)    │ ──────────────▶ │ powercapd (C11, sd-event)    │
│ io.github.powercap.Monitor │  SetLimitWatts  │ io.github.powercap.Daemon    │
│ async GTask telemetry      │  GetStatus      │ Polkit check (allow_active)  │
│ D3cold guard before dGPU   │ ◀────────────── │ timerfd watchdog 15 s        │
└────────────┬───────────────┘                 └───────────┬──────────────────┘
             │ both link                                 │ sysfs (root-owned)
             ▼                                            ▼
┌───────────────────────────────────────────────────────────────────────────┐
│ libpowercap_core.a (static, zero external deps)                           │
│  pc_util (strict parse, atomic write) · pc_discover (cpu/thermal/gpu)     │
│  pc_rapl (PL1/PL2 apply, PL4 never touched) · pc_energy (u64 wraparound)   │
│  pc_state (limit.conf: tmp+fsync+rename) · pc_diag (Markdown self-test)    │
└───────────────────────────────────────────────────────────────────────────┘
```

## Components

- **`libpowercap_core`** — all hardware logic, dependency-free C11. Every path is
  resolved under `POWERCAP_SYSFS_ROOT` (default `/sys`); state under
  `POWERCAP_STATE_DIR` (default `/var/lib/powercapd`). Parsing is strict and
  adversarial-safe (empty/garbage/negative/overflow inputs rejected; missing
  nodes degrade to read-only, never crash).
- **`powercapd`** — `sd_event` loop + `sd-bus` system interface. Methods:
  `SetLimitWatts(d)` (Polkit `io.github.powercap.daemon.set-limit`,
  `allow_active=yes`), `GetStatus() → a{sv}`, `GetBounds() → dd`.
  Startup: load `limit.conf`, capture stock PL4, apply cap, one-shot GNOME power
  profile via `net.hadess.PowerProfiles` over `sd-bus` (no fork/exec),
  CPU tuning (`no_turbo=0`, `hwp_dynamic_boost=1`, governor `powersave`,
  EPP `balance_performance`, 1.2 GHz floor clamped per policy), `0444` on
  `energy_uj`. A 15 s `timerfd`-backed watchdog re-applies the cap against
  BIOS/EC/thermald drift. `--check` prints diagnostics; `--reapply` is the
  one-shot used by `/lib/systemd/system-sleep/powercapd-resume`.
- **`powercap-gui`** — `AdwApplication` (`io.github.powercap.Monitor`),
  `AdwApplicationWindow` + `AdwHeaderBar` (CSD) + `AdwToastOverlay` + `AdwBanner`
  (read-only mode) + `AdwPreferencesPage/Group/ActionRow`, `GtkScale` bounded by
  discovered `constraint_*_min/max_power_uw`, preset buttons, `suggested-action`
  Apply. Telemetry via `g_timeout_add(1500)` + `GTask` worker threads; D-Bus calls
  async. Runtime backend reported in `--self-test` (`GDK_IS_WAYLAND_DISPLAY`).

## Invariants (regression-tested in `tests/test_matrix.c`)

1. **PL4 preservation:** `SetLimitWatts(25)` writes `constraint_0/1 = 25000000`
   and leaves `constraint_2` byte-identical (tested at 150 W and 180 W stock).
2. **D3cold:** when `runtime_status != "active"`, GPU power is reported as
   sleeping and the power rails are not read; `nvidia-smi` is never invoked.
3. **Spike filter:** 590.01 W and negatives rejected; 175.0 W passes.
4. **Energy wraparound:** `cur < prev` across `max_energy_range_uj` yields the
   correct positive wattage.
5. **Clamping:** cap requests clamp to hardware `[min, max]`; freq floor clamps
   to `[cpuinfo_min, cpuinfo_max]` per policy.
6. **Read-only degradation:** AMD/no-RAPL or `EACCES` → telemetry-only mode, no
   crash, no partial writes.

## Security posture

- Daemon is the only root writer; GUI never writes `/sys` directly.
- Polkit: `allow_active=yes`, `allow_inactive=no`, `allow_any=no`.
- `powercapd.service`: `ProtectSystem=strict`, `PrivateTmp`, `NoNewPrivileges`,
  `MemoryDenyWriteExecute`, `LockPersonality`, `RestrictRealtime`,
  `CapabilityBoundingSet=CAP_DAC_OVERRIDE CAP_FOWNER CAP_SYS_ADMIN`,
  `ReadWritePaths=/sys/class/powercap /sys/devices/system/cpu /var/lib/powercapd`.
- State file `/var/lib/powercapd/limit.conf` written atomically
  (temp + `fsync` + `rename` + dir `fsync`), mode 0644, root-owned.
- No MSR access anywhere → Secure Boot / lockdown / VBS safe.

## Test strategy

`tests/test_core.c` (65 checks) and `tests/test_matrix.c` (100 checks) build
complete virtual `/sys` trees in `mkdtemp` dirs (Intel Raptor Lake + RTX 4060,
AMD Ryzen + amdgpu, adversarial/malformed/EACCES trees) and run under
`meson test`, ASan+UBSan, and Valgrind in CI. `tests/test_ui.c` runs under
`weston --backend=headless` (xvfb fallback) with `G_DEBUG=fatal-criticals`.
