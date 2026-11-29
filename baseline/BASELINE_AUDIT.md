# Phase 0 — Forensic Baseline Audit

The task brief referenced `rapl-enforcer.sh` and `rapl-watt-gui.py`; neither file
exists in this workspace. The only prior implementation present is the Python
prototype built in the previous session at `/workspace/throttlestop-linux`
(copies of its two most security-relevant files are kept in
`baseline/python-prototype/` for reference). This audit therefore compares the
requested production spec against that Python prototype.

## Gap analysis

| Axis | Baseline (throttlestop-linux, Python) | Required production target | Gap |
|---|---|---|---|
| Performance / wakeups | Python interpreter ~15–25 MB RSS; polling loops (`time.sleep`); periodic re-apply every 30 s keeps waking the CPU | C11 daemon < 1.5 MB RSS, event-driven (`sd-event`/`sd-bus`/`timerfd`), zero `fork()`/`exec()` in steady state | Language/runtime rewrite; replace polling with events |
| Wayland / GTK4 integration | GTK3/GTK4-via-PyGObject prototype, generic app id, no App-ID/WMClass contract, no backend self-check | Native GTK4 + Libadwaita, `io.github.powercap.Monitor` app id + matching desktop file + `StartupWMClass`, runtime `GDK_IS_WAYLAND_DISPLAY` verification, zero X11 linkage | New native GUI in C; Wayland compliance gate (`ldd` must show no `libX11`/`libxcb`) |
| Security / IPC | Direct root sysfs/MSR writes from the CLI; MSR 0x150 undervolt (blocked under Secure Boot/lockdown); no privilege separation | Secure-Boot-safe (sysfs powercap only, no MSR, no DKMS); root daemon + Polkit `allow_active=yes` so the GUI needs no password; systemd hardening | Drop MSR path entirely; add D-Bus + Polkit + hardened unit |
| Hardware portability | Intel-only paths; intel_pstate-only turbo control | Intel 11th–14th gen/Ultra (RAPL incl. `intel-rapl-mmio`), AMD Ryzen mobile (`amd_pstate`, `k10temp`/`zenpower`, hwmon caps), hybrid NVIDIA/AMD dGPU, Clevo/Tongfang/ASUS/Lenovo/MSI; all paths discovered via `POWERCAP_SYSFS_ROOT` override, zero hardcoded models | Universal discovery layer in `libpowercap_core`; read-only degradation when firmware locks caps |
| PL4 safety (400 MHz PCU lock) | Prototype wrote PL1/PL2 only via RAPL but had no explicit PL4 invariant or stock-PL4 capture | Never touch `constraint_2` (PL4); capture boot-time `orig_pl4_uw` and preserve it | Explicit PL4-preservation invariant + regression tests (150 W / 180 W stock) |
| Packaging / testing | `pyproject.toml` only; unittest against fake sysfs | Native `.deb` (`debian/`, `dh --buildsystem=meson`), lintian, AppStream metainfo, desktop-file-validate, GitHub CI (ASan/UBSan, Valgrind, cppcheck, clang-tidy, shellcheck, headless Wayland UI, apt install smoke) | Full packaging + CI matrix; C test suite over virtual sysfs trees incl. adversarial inputs |

## Baseline verdict

The Python prototype is a useful functional reference (register encodings,
RAPL layout, profile model) but fails every production axis: runtime overhead,
no privilege separation, MSR usage that breaks under Secure Boot/lockdown, no
PL4 guard, no Wayland-native GUI contract, and no native packaging. It is
replaced — not extended — by the C11/Meson implementation in this repository.
