# PowerCap Monitor

Linux CPU package power-cap management and live hardware telemetry. A GTK4/Libadwaita desktop application communicates with a C11 system daemon over D-Bus; privileged hardware changes are handled by the daemon, not the GUI.

> **Validation status:** release candidate documentation for commit [`b2fa8168`](https://github.com/Tobleorene/powercap-monitor/commit/b2fa81686d189d8a8dab52bb27fac7e8f6c0525b), PR [#2](https://github.com/Tobleorene/powercap-monitor/pull/2). Package metadata is `1.2.0`; the release-preparation commit on the PR branch changes documentation and version metadata only. This revision is **not** a new published release: no tag, no GitHub release, no published asset. Maintainer release approval is pending.

## Features

- Controls identified Intel RAPL package PL1 (long-term) and PL2 (short-term) constraints, including dual MSR-backed and MMIO-backed sysfs zones. PL4 peak-power constraints are never intentionally written.
- Separates the committed power ceiling from the effective observed limit. Reports missing or partially enforced backends rather than presenting them as fully controlled.
- Persists the requested ceiling and per-zone stock snapshots; reapplies an active ceiling at startup, resume and periodic watchdog checks without automatically raising a lower protective limit.
- Restores recorded stock PL1/PL2 values through a dedicated D-Bus operation, with exact/clamped outcomes and failure reporting.
- Displays CPU package power, temperatures, clocks, fan and discrete-GPU information when available. Missing or invalid measurements are not presented as valid zero values.
- Uses kernel sysfs interfaces rather than direct raw MSR writes or a custom DKMS driver. Designed for Wayland; GTK's X11 backend is also supported by the tested build.

## Hardware support

The physical reference system is an Erazer Deputy P60i with Intel Core i7-13620H, 16 logical CPUs, dual Intel RAPL package zones and Linux 7.3.0-15-generic. Actual control was validated at 20, 25 and 30 W on that machine. Other Intel laptops and AMD telemetry configurations are design targets and virtual-fixture coverage, not physically certified platforms. Read-only or ambiguous hardware may have telemetry but no writable cap.

## Installation

For the candidate, build the pinned source (the resulting package is `powercap-monitor_1.2.0_amd64.deb`) rather than downloading the published v1.1.2 release asset, which contains older code. On Debian/Ubuntu with compatible build dependencies:

```sh
git clone https://github.com/Tobleorene/powercap-monitor.git powercap-monitor
cd powercap-monitor
git checkout --detach b2fa81686d189d8a8dab52bb27fac7e8f6c0525b
meson setup build -Ddaemon=enabled -Dgui=enabled -Dtests=true
meson compile -C build
meson test -C build --print-errorlogs
dpkg-buildpackage -us -uc -b
```

Before installation, prepare a verified rollback package and back up any existing state. See [Installation and user guide](docs/USER_GUIDE.md). Installing the package may start the privileged service and apply a saved cap. Do not install on hardware you do not administer.

Launch `powercap-gui` as the normal desktop user. Use the slider or a preset and Apply. Stock is an immediate restore operation, not a low-power preset. Start with a modest limit appropriate for your machine; reported bounds are not a thermal safety guarantee.

## Important behavior

A package power ceiling is not a strict instantaneous wattage limit, a GPU limit, or a whole-system power limit. Short measured excursions can occur. Firmware-imposed lower settings are respected by automatic reapplication; explicit user requests are a separate operation. A degraded or partial state needs investigation, not a forced write to sysfs.

The installed Polkit policy is session-based (`allow_active=yes`, `allow_inactive=no`, `allow_any=no` for the two write actions). It is **not** an owner-UID-only policy. See [Security and authorization](docs/SECURITY_MODEL.md) before deploying on a shared system.

## Documentation

- [Installation and user guide](docs/USER_GUIDE.md)
- [Architecture and D-Bus contract](ARCHITECTURE.md)
- [Security and authorization](docs/SECURITY_MODEL.md)
- [Validation and evidence](docs/VALIDATION.md)
- [Release notes — draft](docs/RELEASE_NOTES.md)
- [Maintainer release checklist](docs/MAINTAINER.md)
- [Sanitized hardware validation summary](docs/HARDWARE_VALIDATION.md)
- [Historical baseline audit](baseline/BASELINE_AUDIT.md)

License: MIT (see the repository license).
