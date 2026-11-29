from __future__ import annotations

import argparse
import json
import os
import sys
from dataclasses import asdict

from . import __version__
from .controller import Controller
from .monitor import Monitor
from .paths import Paths
from .profiles import Profile, ProfileStore
from .undervolt import PLANES

ENV_SYSFS = "THROTTLESTOP_LINUX_SYSFS"
ENV_DEV = "THROTTLESTOP_LINUX_DEV"
ENV_CONFIG = "THROTTLESTOP_LINUX_CONFIG_DIR"


def build_paths(args: argparse.Namespace) -> Paths:
    sysfs = args.sysfs or os.environ.get(ENV_SYSFS, "/sys")
    dev = args.dev or os.environ.get(ENV_DEV, "/dev")
    config = args.config_dir or os.environ.get(ENV_CONFIG)
    return Paths(sysfs=sysfs, dev=dev, config_dir=config)


def _parse_on_off(value: str) -> bool:
    v = value.strip().lower()
    if v in ("on", "1", "true", "yes", "enable", "enabled"):
        return True
    if v in ("off", "0", "false", "no", "disable", "disabled"):
        return False
    raise argparse.ArgumentTypeError(f"expected on|off, got {value!r}")


def _parse_uv_pairs(items: list[str]) -> dict[str, float]:
    out: dict[str, float] = {}
    for item in items:
        if "=" not in item:
            raise argparse.ArgumentTypeError(
                f"undervolt expects plane=mV (e.g. core=-80), got {item!r}"
            )
        plane, _, raw = item.partition("=")
        plane = plane.strip().lower()
        if plane not in PLANES:
            raise argparse.ArgumentTypeError(
                f"unknown plane {plane!r}; choose from {sorted(PLANES)}"
            )
        try:
            out[plane] = float(raw)
        except ValueError:
            raise argparse.ArgumentTypeError(f"bad mV value in {item!r}")
    return out


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="throttlestop-linux",
        description="ThrottleStop-like CPU power/thermal/throttle control for Linux (Intel).",
    )
    parser.add_argument("--version", action="version", version=f"%(prog)s {__version__}")
    parser.add_argument("--sysfs", help=f"sysfs root (default /sys, env {ENV_SYSFS})")
    parser.add_argument("--dev", help=f"dev root (default /dev, env {ENV_DEV})")
    parser.add_argument(
        "--config-dir", help=f"config dir (default ~/.config/throttlestop-linux, env {ENV_CONFIG})"
    )
    sub = parser.add_subparsers(dest="command", required=True)

    sub.add_parser("capabilities", help="show detected hardware capabilities")

    p_status = sub.add_parser("status", help="show a one-shot status snapshot")
    p_status.add_argument("--json", action="store_true", help="emit JSON")
    p_status.add_argument(
        "--undervolt", action="store_true", help="also read MSR 0x150 offsets (needs root)"
    )

    p_mon = sub.add_parser("monitor", help="follow status snapshots")
    p_mon.add_argument("--interval", type=float, default=1.0)
    p_mon.add_argument("--count", type=int, default=0, help="0 = forever")
    p_mon.add_argument("--json", action="store_true", help="emit JSON lines")

    p_set = sub.add_parser("set", help="apply a setting immediately (needs root)")
    set_sub = p_set.add_subparsers(dest="set_command", required=True)

    p = set_sub.add_parser("turbo", help="enable/disable Intel Turbo Boost")
    p.add_argument("state", type=_parse_on_off)

    p = set_sub.add_parser("pl1", help="set long-term package power limit (PL1/TDP)")
    p.add_argument("watts", type=float)
    p.add_argument("--time", type=float, default=None, help="time window in seconds")

    p = set_sub.add_parser("pl2", help="set short-term package power limit (PL2)")
    p.add_argument("watts", type=float)
    p.add_argument("--time", type=float, default=None, help="time window in seconds")

    p = set_sub.add_parser("min-freq", help="set per-policy minimum frequency")
    p.add_argument("khz", type=int)

    p = set_sub.add_parser("max-freq", help="set per-policy maximum frequency (cap)")
    p.add_argument("khz", type=int)

    p = set_sub.add_parser("epp", help="set energy performance preference on all policies")
    p.add_argument("value")

    p = set_sub.add_parser("bd-prochot", help="enable/disable bidirectional PROCHOT (MSR 0x1FC)")
    p.add_argument("state", type=_parse_on_off)

    p = set_sub.add_parser("undervolt", help="set voltage offsets via MSR 0x150 (root, unlocked CPUs only)")
    p.add_argument("planes", nargs="+", type=str, help="plane=mV, e.g. core=-80 cache=-80")
    p.add_argument("--force", action="store_true", help="allow positive offsets")

    p_prof = sub.add_parser("profile", help="manage named profiles")
    prof_sub = p_prof.add_subparsers(dest="profile_command", required=True)
    prof_sub.add_parser("list", help="list profiles")
    p = prof_sub.add_parser("show", help="show a profile as JSON")
    p.add_argument("name")
    p = prof_sub.add_parser("apply", help="apply a profile now (needs root)")
    p.add_argument("name")
    p = prof_sub.add_parser("save", help="save a profile")
    p.add_argument("name")
    p.add_argument("--from-current", action="store_true", help="start from current hardware state")
    p.add_argument("--turbo", type=_parse_on_off)
    p.add_argument("--pl1", type=float)
    p.add_argument("--pl1-time", type=float)
    p.add_argument("--pl2", type=float)
    p.add_argument("--pl2-time", type=float)
    p.add_argument("--min-freq", type=int)
    p.add_argument("--max-freq", type=int)
    p.add_argument("--epp")
    p.add_argument("--bd-prochot", type=_parse_on_off)
    p.add_argument("--uv", nargs="+", default=[], help="plane=mV pairs")
    p = prof_sub.add_parser("delete", help="delete a profile")
    p.add_argument("name")
    p = prof_sub.add_parser("use", help="set the default profile for AC or battery")
    p.add_argument("name")
    g = p.add_mutually_exclusive_group(required=True)
    g.add_argument("--ac", action="store_true")
    g.add_argument("--battery", action="store_true")

    p_daemon = sub.add_parser("daemon", help="run the profile daemon in the foreground")
    p_daemon.add_argument("--poll", type=float, default=2.0, help="AC-state poll interval (s)")
    p_daemon.add_argument(
        "--reapply", type=float, default=30.0, help="periodic re-apply interval (s), 0=off"
    )

    sub.add_parser("gui", help="launch the GTK GUI")
    return parser


def _profile_from_args(args: argparse.Namespace) -> Profile:
    profile = Profile(name="adhoc")
    cmd = args.set_command
    if cmd == "turbo":
        profile.turbo = args.state
    elif cmd == "pl1":
        profile.pl1_watts = args.watts
        profile.pl1_time_s = args.time
    elif cmd == "pl2":
        profile.pl2_watts = args.watts
        profile.pl2_time_s = args.time
    elif cmd == "min-freq":
        profile.min_freq_khz = args.khz
    elif cmd == "max-freq":
        profile.max_freq_khz = args.khz
    elif cmd == "epp":
        profile.epp = args.value
    elif cmd == "bd-prochot":
        profile.bd_prochot = args.state
    elif cmd == "undervolt":
        profile.undervolt = _parse_uv_pairs(args.planes)
        profile._force = args.force
    return profile


def _snapshot_to_dict(snap) -> dict:
    d = asdict(snap)
    return d


def _print_status(snap, as_json: bool) -> None:
    if as_json:
        print(json.dumps(_snapshot_to_dict(snap), indent=2, default=str))
        return
    power = f"{snap.package_power_w:6.1f} W" if snap.package_power_w is not None else "  n/a "
    temp = f"{snap.package_temp_c:5.1f} C" if snap.package_temp_c is not None else "  n/a "
    turbo = {True: "on", False: "off", None: "n/a"}[snap.turbo]
    ac = {True: "AC", False: "battery", None: "unknown"}[snap.on_ac]
    print(f"time        : {time_str(snap.timestamp)}")
    print(f"power state : {ac}")
    print(f"driver      : {snap.driver or 'n/a'}   turbo: {turbo}")
    print(f"package     : temp {temp}  power {power}")
    if snap.tjmax_c is not None:
        print(f"tjmax       : {snap.tjmax_c:.0f} C")
    for p in snap.policies:
        print(
            f"{p.name:10s} : {p.cur_mhz:7.0f} MHz (min {p.min_mhz:.0f}, max {p.max_mhz:.0f})"
            f"  gov={p.governor} epp={p.epp or '-'}"
        )
    if snap.pl1_watts is not None:
        print(
            f"limits      : PL1 {snap.pl1_watts:.1f} W / {snap.pl1_time_s:.3f} s,"
            f" PL2 {snap.pl2_watts:.1f} W / {snap.pl2_time_s:.3f} s"
        )
    if snap.throttle_active:
        print(f"THROTTLE    : active {', '.join(snap.throttle_active)}")
    elif snap.throttle_logs:
        print(f"throttle    : (logs: {', '.join(snap.throttle_logs)})")
    else:
        print("throttle    : none")
    if snap.undervolt_mv:
        uv = " ".join(f"{k}={v:.1f}mV" for k, v in sorted(snap.undervolt_mv.items()))
        print(f"undervolt   : {uv}")


def time_str(ts: float) -> str:
    import datetime

    return datetime.datetime.fromtimestamp(ts).strftime("%Y-%m-%d %H:%M:%S")


def cmd_capabilities(paths: Paths, args) -> int:
    caps = Controller(paths).capabilities()
    if getattr(args, "json", False):
        print(json.dumps(caps, indent=2, default=str))
    else:
        for key, value in caps.items():
            print(f"{key:20s}: {value}")
    return 0


def cmd_status(paths: Paths, args) -> int:
    mon = Monitor(paths)
    snap = mon.snapshot(read_undervolt=getattr(args, "undervolt", False))
    _print_status(snap, args.json)
    return 0


def cmd_monitor(paths: Paths, args) -> int:
    mon = Monitor(paths)
    mon.snapshot()
    count = 0
    while args.count == 0 or count < args.count:
        snap = mon.snapshot()
        if args.json:
            print(json.dumps(_snapshot_to_dict(snap), default=str), flush=True)
        else:
            _print_status(snap, False)
            print("---")
        count += 1
        if args.count == 0 or count < args.count:
            import time

            time.sleep(max(args.interval, 0.05))
    return 0


def cmd_set(paths: Paths, args) -> int:
    profile = _profile_from_args(args)
    force = getattr(profile, "_force", False)
    if args.set_command == "undervolt":
        from .undervolt import Undervolt, UndervoltOffsets

        cpus = Controller(paths).cpu.online_cpus() or [0]
        uv = Undervolt(paths, cpus)
        uv.apply(UndervoltOffsets.from_dict(profile.undervolt), force=force)
        print(f"applied undervolt: {profile.undervolt}")
        return 0
    actions = Controller(paths).apply(profile)
    for a in actions:
        print(a)
    if not actions:
        print("nothing to apply (unsupported or empty setting)", file=sys.stderr)
    return 0


def cmd_profile(paths: Paths, args) -> int:
    store = ProfileStore.load(paths.profiles_file())
    cmd = args.profile_command
    if cmd == "list":
        for name in store.names():
            marker = ""
            if store.default_ac == name:
                marker += " [ac]"
            if store.default_battery == name:
                marker += " [battery]"
            print(name + marker)
        if not store.names():
            print("(no profiles; create one with: throttlestop-linux profile save NAME ...)")
        return 0
    if cmd == "show":
        print(json.dumps(store.get(args.name).to_dict(), indent=2))
        return 0
    if cmd == "apply":
        profile = store.get(args.name)
        actions = Controller(paths).apply(profile)
        for a in actions:
            print(a)
        return 0
    if cmd == "save":
        if args.from_current:
            profile = Controller(paths).read_current()
            profile.name = args.name
        else:
            profile = Profile(name=args.name)
        if args.turbo is not None:
            profile.turbo = args.turbo
        if args.pl1 is not None:
            profile.pl1_watts = args.pl1
        if args.pl1_time is not None:
            profile.pl1_time_s = args.pl1_time
        if args.pl2 is not None:
            profile.pl2_watts = args.pl2
        if args.pl2_time is not None:
            profile.pl2_time_s = args.pl2_time
        if args.min_freq is not None:
            profile.min_freq_khz = args.min_freq
        if args.max_freq is not None:
            profile.max_freq_khz = args.max_freq
        if args.epp is not None:
            profile.epp = args.epp
        if args.bd_prochot is not None:
            profile.bd_prochot = args.bd_prochot
        if args.uv:
            profile.undervolt = _parse_uv_pairs(args.uv)
        store.add(profile)
        store.save()
        print(f"saved profile {args.name!r} -> {paths.profiles_file()}")
        return 0
    if cmd == "delete":
        store.delete(args.name)
        store.save()
        print(f"deleted profile {args.name!r}")
        return 0
    if cmd == "use":
        store.set_default(args.name, on_ac=args.ac)
        store.save()
        print(f"default profile on {'AC' if args.ac else 'battery'}: {args.name!r}")
        return 0
    return 2


def cmd_daemon(paths: Paths, args) -> int:
    from .daemon import run

    return run(paths, poll_interval=args.poll, reapply_interval=args.reapply)


def cmd_gui(paths: Paths, args) -> int:
    from .gui import launch

    return launch(paths)


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    paths = build_paths(args)
    try:
        if args.command == "capabilities":
            return cmd_capabilities(paths, args)
        if args.command == "status":
            return cmd_status(paths, args)
        if args.command == "monitor":
            return cmd_monitor(paths, args)
        if args.command == "set":
            return cmd_set(paths, args)
        if args.command == "profile":
            return cmd_profile(paths, args)
        if args.command == "daemon":
            return cmd_daemon(paths, args)
        if args.command == "gui":
            return cmd_gui(paths, args)
    except PermissionError as exc:
        print(f"permission denied: {exc} (run as root, e.g. sudo/pkexec or via the systemd daemon)", file=sys.stderr)
        return 1
    except (KeyError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 2


if __name__ == "__main__":
    sys.exit(main())
