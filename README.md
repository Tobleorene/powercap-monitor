# PowerCap Monitor

Universal **gaming-laptop CPU power cap & live hardware telemetry suite** for
Linux — a native GNOME/Wayland (GTK4 + Libadwaita) application plus a hardened
C11 system daemon, distributed as a native `.deb`.

- **App ID:** `io.github.powercap.Monitor` (matching desktop file + `StartupWMClass`)
- **Daemon:** `powercapd` on the system bus (`io.github.powercap.Daemon`), Polkit-gated
- **Scope:** Intel Core 11th–14th Gen / Core Ultra, AMD Ryzen Mobile, hybrid
  NVIDIA Optimus / AMD switchable dGPUs, Clevo/Tongfang/ASUS/Lenovo/MSI chassis
- **Secure Boot / kernel lockdown safe:** sysfs RAPL only — no raw MSR writes, no DKMS

## Install (Debian/Ubuntu)

```sh
sudo apt install ./powercap-monitor_1.1.1_amd64.deb
sudo systemctl enable --now powercapd.service
powercap-gui --self-test     # on-device diagnostics as Markdown
powercap-gui                # the GUI
```

Build from source on any distro:

```sh
meson setup build && meson compile -C build && sudo meson install -C build
# or: make build test sanitize deb
```

## Usage

- Drag the **power cap slider** (bounded by the discovered hardware min/max TDP),
  use presets `25/35/45/65 W` or `Stock`, then **Apply**. The GUI calls
  `powercapd.SetLimitWatts` over the system bus; the active desktop user is
  authorized by Polkit (`allow_active=yes`) — no password prompt.
- Telemetry refreshes every 1.5 s without blocking the Wayland main loop:
  CPU/NVMe temperature, fan RPM, avg/peak clocks, live package wattage
  (RAPL `energy_uj` delta with 64-bit wraparound math), dGPU state.
- `powercap-gui --self-test` and `powercapd --check` print a Markdown diagnostic
  block (display backend, daemon/D-Bus/Polkit health, PL1/PL2/PL4, dGPU D3cold)
  ready to paste into a GitHub issue.

## The 400 MHz PL4 lock and how we prevent it

On Intel H-series mobile CPUs the PCU can latch a 400 MHz clock when the
**PL4** peak-power breaker (`constraint_2`) trips. Tools that clamp *all*
power constraints to a low TDP cause exactly this. `powercapd` applies the
user cap **only to PL1 (`constraint_0`) and PL2 (`constraint_1`)**, captures
the boot-time stock PL4 into `/var/lib/powercapd/limit.conf`
(`orig_pl4_uw`), and never writes `constraint_2`. Regression-tested with
stock PL4 of 150 W and 180 W.

## Wayland-native compliance

The GUI never links `libX11`/`libxcb`, never sets `GDK_BACKEND=x11`, and uses no
X11-only APIs. CI verifies via `readelf -d` that `powercap-gui` has no **direct**
`DT_NEEDED` on libX11/libxcb (libgtk-4 itself links X11 transitively for its own
X11 backend; we never call it) and runs the UI test under `weston --backend=headless` with
`G_DEBUG=fatal-criticals`. `--self-test` reports the runtime backend via
`GDK_IS_WAYLAND_DISPLAY` and warns if `WAYLAND_DISPLAY` is set but GDK fell
back to X11/XWayland.

## dGPU D3cold guard

Before any GPU power read, the GUI checks
`/sys/bus/pci/devices/<addr>/power/runtime_status`. If it is not `"active"`,
the GPU is shown as `Sleeping (D3cold — 0 W)` and **never woken** (no
`nvidia-smi` call). Uninitialized register spikes (`> 300 W` or `< 0 W`, e.g.
the NVIDIA `590.01 W` idle bug) are filtered, while valid mobile dGPU loads
(150–175 W) pass through.

## Development

```sh
make build          # meson + ninja, strict flags (-Werror -Wconversion ...)
make test           # meson test: unit-core + hw-matrix (virtual sysfs trees)
make sanitize       # ASan+UBSan build + tests
make lint           # clang-tidy/cppcheck when present, always gcc -fanalyzer
make shellcheck     # shellcheck when present, always sh -n/bash -n
make check-x11      # ldd gate: no libX11/libxcb in the GUI
make deb            # dpkg-buildpackage, or dpkg-deb fallback
```

All `/sys` and `/var` paths are discovered at runtime and overrideable via
`POWERCAP_SYSFS_ROOT` and `POWERCAP_STATE_DIR` (used by the test matrix).

### Live hardware acceptance test

`tools/powercap-live-test.sh` (source only — **not shipped in the `.deb`**) runs a
7-check live verification on real hardware (Polkit sweep, dual-RAPL + PL4
preservation, periodic watchdog, 25 W load physics, dGPU D3cold, daemon
footprint/zero-fork, restart persistence) and writes a Markdown report to
`/tmp/powercap-live-report.txt`:

```sh
curl -LO https://raw.githubusercontent.com/Tobleorene/powercap-monitor/main/tools/powercap-live-test.sh
bash -n powercap-live-test.sh && bash powercap-live-test.sh   # from a GNOME Wayland terminal
cat /tmp/powercap-live-report.txt
```

See [ARCHITECTURE.md](ARCHITECTURE.md) for the design, and
[baseline/BASELINE_AUDIT.md](baseline/BASELINE_AUDIT.md) for the baseline
gap analysis. License: MIT.
