# Installation and user guide

Applies to the unreleased release candidate `b2fa81686d189d8a8dab52bb27fac7e8f6c0525b` (package metadata `1.2.0`). The maintainer's local validation package was named `powercap-monitor_1.1.2_amd64.deb` because it predated the metadata bump; the release-candidate package is named `powercap-monitor_1.2.0_amd64.deb`. The published v1.1.2 asset contains older code and is not the tested candidate.

## Requirements and preparation

Linux with systemd, a system D-Bus broker, Polkit, readable kernel powercap/hwmon interfaces and a GTK4-compatible desktop. Build requirements include a C compiler, Meson >= 1.1, Ninja, pkg-config, libsystemd development files, GTK >= 4.12, Libadwaita >= 1.4 and Debian packaging tools (debhelper compat 13). On a suitable Debian/Ubuntu release, the following installs the build dependencies; review the package manager transaction first:

```sh
sudo apt install build-essential git meson ninja-build pkg-config \
  libsystemd-dev libgtk-4-dev libadwaita-1-dev debhelper dpkg-dev
```

Before replacing a working installation, record its version, service configuration, RAPL names/values and saved state. Keep a known-good installation package and verify its checksum against the release manifest. Keep it in a different directory from the candidate package. Back up `/var/lib/powercapd/limit.conf` if present; keep the backup private and tied to this machine. Do not copy another machine's stock values.

Build and test using the pinned commands in [README](../README.md). The tested candidate was built locally with GCC 15.3.0, libsystemd 261, GTK 4.24.1 and Libadwaita 1.10.0. The test build includes virtual sysfs fixtures; it is not a substitute for the live acceptance gate.

## Controlled package installation

Save work, stop heavy workloads and close the GUI before installing. A verified rollback package and state backup should already be available. Record the SHA-256 of the newly built `.deb`. From the checkout, the Debian build normally puts the package in the parent directory.

```sh
sha256sum ../powercap-monitor_1.2.0_amd64.deb
sudo dpkg -i ../powercap-monitor_1.2.0_amd64.deb
sudo systemctl enable --now powercapd.service
sudo systemctl restart powercapd.service
systemctl status powercapd.service --no-pager
```

If a command fails, stop and examine the error rather than continuing. Installation/service startup can apply a saved ceiling and perform active-cap startup tuning. See the architecture document for those side effects. A valid legacy state file can be migrated to per-zone snapshots; an invalid file is not automatically activated or rewritten by the state loader path.

## Everyday use

Run `powercap-gui` or open PowerCap Monitor from the desktop menu. The slider and numeric presets (25/35/45/65 W) select a request; Apply submits it. The Stock button invokes RestoreStock directly. The daemon reports the actual available range; an observed-default bound is not a hardware-certified safe range. Use conservative settings and respect manufacturer thermal limits.

- Requested: committed cap, or zero when inactive.
- Effective: observed power limit, which can be lower than the requested ceiling.
- CPU power: sampled package power, not the power of the entire laptop.
- Verified zones: successfully observed required control zones; check Partial and Enforcing as well.
- A dash or unavailable reading is not necessarily zero. Fan and GPU sensor availability varies by model.

Stock restores the saved per-zone PL1/PL2 where possible. It can remove the cap and allow substantially higher CPU power; use it when idle, not during stress testing. `exact` indicates matching recorded stock; `clamped` indicates a bounded restoration. An error or partial result requires inspection; do not assume all writes were undone. Stock does not promise to revert every unrelated CPU governor or power-profile setting.

## Diagnostics (read only)

```sh
systemctl status powercapd --no-pager -l
journalctl -u powercapd -b --no-pager
powercapd --check
powercap-gui --self-test
busctl --system call io.github.powercap.Daemon /io/github/powercap/Daemon io.github.powercap.Daemon GetStatus
busctl --system call io.github.powercap.Daemon /io/github/powercap/Daemon io.github.powercap.Daemon GetBounds
grep -H . /sys/class/powercap/*/name
grep -H . /sys/class/powercap/*/constraint_*_power_limit_uw
```

Review diagnostics before sharing them publicly; redact personal paths, usernames, hostnames and unrelated journal data. `--reapply` is **not** a read-only diagnostic; it is a privileged resume helper.

## Troubleshooting

| Symptom | Recommended action |
|---|---|
| Service missing or failed | Check installation, service status and journal. Resolve dependencies; do not manually write RAPL registers. |
| Not authorized | Run the GUI from the active local desktop session. Check the installed Polkit policy and local administrative rules; do not weaken global permissions. |
| Partial or unavailable backend | Inspect ZoneStatus, RequiredZones, VerifiedZones, Verify and kernel/firmware conditions. Do not force a higher limit. |
| Effective below Requested | May reflect protective hardware limits or temporary bounds. The committed ceiling is preserved on automatic reapplication. |
| Power invalid after resume/restart | Allow a fresh pair of energy samples; if it remains invalid, collect diagnostics. |
| Missing fan/GPU telemetry | Sensor support varies. The GPU guard avoids reading power when its runtime state is not suitable. Do not wake a sleeping GPU solely to obtain a reading. |
| Invalid state file | Preserve a copy and investigate. Do not invent stock data or blindly delete the state file. |

## Rollback (prepared, not physically exercised in this gate)

Use a known-good, checksum-verified package and a matching state backup from the same machine. Stop workloads and close the GUI. Record current state and limits. Stop the service before replacing its state, preserve the current state separately, restore the known-good file with root ownership and restrictive permissions, and reinstall the old package through the package manager. Package scripts may start the service. Verify service status, D-Bus status and every package PL1/PL2/PL4 against the known-good baseline before resuming work. If the previous version cannot interpret current state, use its corresponding backup; never fabricate stock values. Avoid purge because it removes the saved state directory. If restoration cannot be confirmed, stop further changes and seek maintainer assistance. Stopping the daemon does not itself restore stock limits.
