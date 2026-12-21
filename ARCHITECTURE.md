# Architecture

Reference source: [`b2fa8168`](https://github.com/Tobleorene/powercap-monitor/tree/b2fa81686d189d8a8dab52bb27fac7e8f6c0525b) (validated production code). This document supersedes the pre-QA architecture description. The release-preparation commit on PR #2 changes documentation and version metadata (`1.2.0`) only — see [release notes](docs/RELEASE_NOTES.md).

```mermaid
flowchart LR
    GUI[GTK4 / Libadwaita GUI] -->|system D-Bus| D[powercapd: sd-bus + sd-event]
    D -->|authorize write request| P[Polkit authority]
    D --> C[libpowercap_core]
    GUI -->|non-package telemetry| C
    C --> S[Kernel sysfs: RAPL / hwmon / cpufreq]
    D --> F[Persistent state: limit.conf]
    R[Resume hook and login1 signal] --> D
```

The resume hook invokes the daemon binary in one-shot `--reapply` mode; the login1 signal is handled by the running daemon. The service also has a 15-second watchdog. The core library is statically linked; GUI and daemon use different library responsibilities. The GUI consumes daemon package-power telemetry instead of independently producing a competing RAPL power estimate.

## Components and paths

| Component | Responsibility |
|---|---|
| `src/core/pc_rapl.c` | package discovery, named constraints, bounds, writes/read-back, protective ceiling enforcement, stock restoration |
| `src/core/pc_state.c` | strict parsing, per-zone persistence, snapshot merge |
| `src/core/pc_energy.c` | energy-delta and wraparound calculations |
| `src/core/pc_discover.c` | CPU, temperature, GPU discovery and sensor handling |
| `src/core/pc_util.c`, `pc_diag.c` | common parsing/I/O and diagnostics |
| `src/daemon/powercapd.c` | privileged system bus service, authorization, inventory, watchdog, telemetry and recovery |
| `src/gui/` | unprivileged asynchronous GTK4/Libadwaita interface |

Default sysfs root `/sys`, state directory `/var/lib/powercapd`. Test fixtures use `POWERCAP_SYSFS_ROOT` and `POWERCAP_STATE_DIR`; do not set these overrides on a production service. Service file `data/powercapd.service`, policy `data/io.github.powercap.Daemon.policy`, system bus configuration `data/io.github.powercap.Daemon.conf`.

## Power-control invariants

Identify `long_term` and `short_term` by constraint name; ambiguous naming must not be treated as a confirmed writable package. Legacy index handling is guarded; fixed index assumptions are not valid for every machine. Only selected package control zones are targeted; subdomains (core, uncore, PSys, etc.) are not package targets. PL4 (`peak_power`) is read for preservation checks, not used as a writable cap.

Explicit user SetLimitWatts requests are bounded and applied to the selected required zones, with read-back verification and partial/error reporting. Automatic reapplication is a **ceiling** operation: freshly observed lower protective limits are preserved, and unreadable values do not justify a raise. Required-zone inventory includes known missing backends. A visible subset does not justify a full-enforcement report. Reported bound provenance matters; observed-default is not a guarantee of safe operation across the range.

Committed target and effective value are distinct. A temporary constraint or missing backend does not replace the saved target. A previously lower limit is not automatically forced upward after recovery. Physical writes are not a multi-register atomic transaction; a partial failure can leave partial changes, which must be reported rather than represented as success.

## Persistent state

Root-owned service state at `/var/lib/powercapd/limit.conf`, with integer microwatt values. Illustrative excerpt from the reference machine:

```ini
limit_uw=25000000
orig_pl4_uw=150000000
orig_pl1_uw=100000000
orig_pl2_uw=115000000
zone.intel-rapl:0.pl1_uw=100000000
zone.intel-rapl:0.pl2_uw=115000000
zone.intel-rapl-mmio:0.pl1_uw=100000000
zone.intel-rapl-mmio:0.pl2_uw=115000000
```

These values are machine-specific observations, not universal factory defaults. `limit_uw=0` is a valid inactive record. The shared validator requires a target, rejects invalid recognized numeric values, duplicate fields, malformed zone keys, missing zone pairs, excessive zone counts and oversized records. Unknown well-formed non-zone keys remain tolerated for compatibility. Invalid records do not activate a cap; parser outputs are cleared on failure. Legacy global stock may seed legacy migration, but modern unmatched zones do not borrow another zone's stock. Offline stock snapshots are retained.

## D-Bus API

Bus name and interface: `io.github.powercap.Daemon`. Object: `/io/github/powercap/Daemon`.

| Method | Input | Output | Access |
|---|---|---|---|
| `GetStatus` | none | `a{sv}` | read |
| `GetBounds` | none | `dd` (min/max watts) | read |
| `SetLimitWatts` | `d` (watts) | empty | Polkit set-limit |
| `RestoreStock` | none | `s` (`exact` or `clamped` on success) | Polkit restore-stock |

Write failures are D-Bus errors; do not infer success from a missing payload. A standalone `--reapply` invocation preserves its zero-exit convention in degraded cases: consult its output and live status, not just exit status.

Selected status keys (types in parentheses): `LimitWatts`, `RequestedWatts`, `EffectiveWatts` (s, decimal watts); `PowerWatts` (d), `PowerValid` (b); `VerifiedZones`, `RequiredZones` (s, counts); `Partial`, `Enforcing` (b); `Mode`, `Backend`, `Verify`, `ZoneStatus` (s); `PL1Watts`, `PL2Watts`, `PL4WattsPreserved` (s); `MinWatts`, `MaxWatts` (d); `BoundsSource`, `StockPL1Watts`, `StockPL2Watts` (s). Consumers must handle missing fields and use PowerValid before displaying PowerWatts.

## Lifecycle and telemetry

An active saved cap can trigger CPU startup tuning (turbo/boost controls, powersave governor, balance_performance EPP, a per-policy clamped frequency floor) and a request for the performance power profile. With no active cap, that startup tuning path is skipped. RestoreStock is not a full reversal of CPU/profile tuning. Resume resets stale power sampling. Energy sampling tracks source identity and counter range to avoid interpreting a backend change as a power delta. GUI callbacks must not overwrite valid daemon package power with independent stale samples; missing/invalid data is cleared.

GPU runtime status gates power reads; unavailable state is not proof of physical D3cold. No `nvidia-smi` invocation is required for that telemetry path. GTK uses asynchronous polling and D-Bus calls; no direct X11 API dependency is intended. Native Wayland and GTK X11 paths passed the reported tests.

See [security model](docs/SECURITY_MODEL.md) and [validation](docs/VALIDATION.md) for guarantees and their limits.
