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
  `allow_active=yes`), `GetStatus() → a{sv}` (includes `Backend`, `Verify`,
  `ZoneStatus`), `GetBounds() → dd`.
  Startup: load `limit.conf`, capture stock PL4, apply cap, one-shot GNOME power
  profile via `net.hadess.PowerProfiles` over `sd-bus` (no fork/exec),
  CPU tuning (`no_turbo=0`, `hwp_dynamic_boost=1`, `boost=1` when present,
  governor `powersave`, EPP `balance_performance`, 1.2 GHz floor clamped per
  `policy*`/per-CPU `cpufreq` domain to its own `[cpuinfo_min, cpuinfo_max]`),
  `0444` on the telemetry zone's `energy_uj`. A 15 s `timerfd`-backed watchdog
  detects EC/thermald drift (`DRIFT_DETECTED`) and re-applies the cap.
  `--check` prints diagnostics; `--reapply` is the one-shot used by
  `/lib/systemd/system-sleep/powercapd-resume`.

### Universal RAPL adaptation (`pc_rapl_scan`, dual-zone safe)

- **Telemetry zone** = package-level zone (`name` starts with `package`) exposing
  readable `energy_uj` + `max_energy_range_uj`, preferring MSR `intel-rapl:0`
  over `intel-rapl-mmio:0` (which never exposes `energy_uj`). Sub-domains
  (`core`/`uncore`/`dram`/`psys`) are never selected.
- **Control zones** = *all* package zones with writable `long_term`/`short_term`.
  `pc_rapl_apply_cap` writes the clamped cap to **every** control zone (the PCU
  enforces `min(MSR_PL, MMIO_PL)`, so single-zone writes can stick at the lower
  BIOS/EC value), while **never** writing any constraint named `peak_power` (PL4).
- **Name-based resolution:** PL1/PL2/PL4 are found via `constraint_<N>_name`
  (`N = 0..7`); indices 0/1/2 are only a fallback when the `*_name` files are
  absent but the constraint files exist.
- **Bounds sanitization:** `max_power_uw` of `0` or `> 300 W` is ignored; fallback
  chain → `constraint_0_max_power_uw` → stock PL2/PL1 → safe `15–150 W`;
  `min < max` is always enforced.
- **Read-back verification:** after each write the constraint is read back
  (±1 W tolerance) and each zone is classified `applied` / `locked-by-firmware`
  / `read-only` / `drift-detected`. `GetStatus` exposes a backend summary
  (`Intel RAPL (MSR + MMIO)`, `Intel RAPL (MSR)`, `AMD Telemetry-Only`,
  `Firmware-Locked (Read-Only)`), mirrored in `--self-test`/`--check` and shown
  as an `AdwBanner` in the GUI when power writes are locked.
- **`powercap-gui`** — `AdwApplication` (`io.github.powercap.Monitor`),
  `AdwApplicationWindow` + `AdwHeaderBar` (CSD) + `AdwToastOverlay` + `AdwBanner`
  (read-only mode) + `AdwPreferencesPage/Group/ActionRow`, `GtkScale` bounded by
  discovered `constraint_*_min/max_power_uw`, preset buttons, `suggested-action`
  Apply. Telemetry via `g_timeout_add(1500)` + `GTask` worker threads; D-Bus calls
  async. Runtime backend reported in `--self-test` (`GDK_IS_WAYLAND_DISPLAY`).

## Invariants (regression-tested in `tests/test_matrix.c`)

1. **PL4 preservation:** `SetLimitWatts(25)` writes the `long_term`/`short_term`
   constraints to `25000000` on **every** control zone and leaves every
   `peak_power` constraint byte-identical (tested at 150 W and 180 W stock,
   including dual MSR+MMIO zones and swapped constraint indices).
2. **D3cold:** when `runtime_status != "active"`, GPU power is reported as
   sleeping and the power rails are not read; `nvidia-smi` is never invoked.
3. **Spike filter:** 590.01 W and negatives rejected; 175.0 W passes.
4. **Energy wraparound:** `cur < prev` across `max_energy_range_uj` yields the
   correct positive wattage.
5. **Clamping:** cap requests clamp to hardware `[min, max]`; freq floor clamps
   to `[cpuinfo_min, cpuinfo_max]` per policy.
6. **Read-only degradation:** AMD/no-RAPL or `EACCES` → telemetry-only mode, no
   crash, no partial writes; firmware lock bit (write succeeds, register
   unchanged) → `locked-by-firmware`, never reported as success.
7. **Dual-RAPL:** with `intel-rapl:0` + `intel-rapl-mmio:0` coexisting, telemetry
   comes from the MSR zone and a 65 W cap lands on both zones while PL4 stays
   180 W on both.
8. **Broken BIOS bounds:** `max_power_uw` of `0` or `4096000000` sanitize to the
   stock PL2 (or the 15–150 W fallback); `min < max` always holds.
9. **Heterogeneous cores:** the 1.2 GHz floor clamps to 1200000 kHz on P/E
   clusters and 900000 kHz on an LP-E domain with a 900 MHz `cpuinfo_max_freq`;
   `boost` node handled; Intel-only nodes are skipped on AMD.

## Security posture

- Daemon is the only root writer; GUI never writes `/sys` directly.
- Polkit: `allow_active=yes`, `allow_inactive=no`, `allow_any=no`.
- `powercapd.service`: `ProtectSystem=strict`, `PrivateTmp`, `NoNewPrivileges`,
  `MemoryDenyWriteExecute`, `LockPersonality`, `RestrictRealtime`,
  `CapabilityBoundingSet=CAP_DAC_OVERRIDE CAP_FOWNER`,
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
