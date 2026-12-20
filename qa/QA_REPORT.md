# PowerCap Monitor 1.1.2 • Private QA report

**NO-GO.** Do not promote this revision or run the live tuning script. Three P0 findings were reproduced in virtual fixtures. A fourth concerns GUI callback lifetime by source inspection. See BUG_REPORT.md for evidence and fixes.

## Scope and accounting

The GitHub connector resolved main and v1.1.2 to c29e8826ca7f16e0c683728005312d461d33e6e2. No difference. Git transport was unavailable. The audit used 40 individual GitHub files pinned to that SHA and checked against returned blob IDs. See logs/source-blobs.txt. The local branch qa/v1.1.2-audit starts from a reconstructed subset, not the upstream Git history. No production edits, remote pushes, live probes, privileged commands or service installation. Apply the enclosed QA-only patch to the original revision.

|Measure|Result|
|---|---|
|C translation units reviewed|11 production and 3 existing test files, with targeted review of GUI, diagnostics and test entry points|
|Whole upstream C files compiled|6 core and 2 tests. Additional selected daemon functions compiled inside one independent harness|
|Existing suites|2 PASS, 1 BLOCKED. 340 assertions passed per build|
|Independent|91 executed, 64 PASS, 27 FAIL per build|
|Total counted units|93 executed, 66 PASS, 27 FAIL, 1 BLOCKED, 0 SKIPPED, 0 NOT RUN out of 94 scheduled suite/case units|
|Additional coverage groups outside that denominator|4 BLOCKED groups (UI1–5 grouped, BUS, PKG, PERF), 1 SKIPPED, 2 NOT RUN. No physical results|
|Confirmed findings|P0 4, P1 5, P2 6, P3 1. Four additional suspected risks. Several cases share a cause|
|Compiler and analyzer|GCC 14.2.0 Linux x86-64, six strict core compiles with zero warnings, six -fanalyzer passes without diagnostics|
|Sanitizers|ASan no reported address violations on executed paths. Four float-cast-overflow diagnostics at one site. LeakSanitizer runtime failed before a leak verdict, rerun with detect_leaks=0. Leak count N/A|

Build modes were -Og -g, -O2 and -O1 -g with ASan, UBSan and explicit float-cast-overflow. Same failing IDs across modes. Repetitions do not inflate the totals. Counts combine suites and cases, never individual upstream assertions. Strict flags apply separately at -O2 with FORTIFY 3. A clean strict core build does not establish a clean application build. Commands and return codes are in logs/run.log, original leak failure in logs/lsan.log. Meson, Ninja, Clang, Valgrind, cppcheck, shellcheck, appstreamcli and development dependencies for GTK, Adwaita and libsystemd were absent. No network package install. Full Meson, CI, release artifacts and package reproducibility unverified.

## Execution model

The runner extracts unchanged callback bodies by line range for this exact source version. It substitutes event scheduling, sleep messages and authorization transport. Only the application logic is under test. Auth denial is injected at reply_set_limit and an unavailable non-root setup is simulated separately. There is no real Polkit exchange. Dummy boot starts at state loading, excluding CPU tuning, profile and permissions. The write wrapper rejects absolute and parent paths. Fixtures use no symlinks. Existing core suites use their own temporary roots. File modes reproduce permission failure for ordinary users. Regular files cannot simulate firmware arbitration. The 40 W ceiling in R11 is inferred from current readings, not a hardware specification.

Completed per mode: 10,000 calls with a 25 W oracle (final return checked), 1,000 dual changes with 4,000 attempted writes, 1,000 checked state round trips and 1,000 NVMe polls with two sensors plus 1,000 empty polls. No process timeouts. R12 accepted every call but remained at 25 W. R09 preserved reordered named peak. R10 failed without names. F14 retained all four original fields from a capped restart. These loops give no daemon CPU, RSS, process, thread, FD or latency measurement. No explicit daemon fork/exec path was identified. Runtime zero-fork remains unverified.

## Architecture and handoff comparison

- Core functions use caller-owned paths and fixed zone arrays. pc_util handles bounded reads, writes and temporary-file replacement. pc_diag returns an allocated report. State writes use fsync and rename, yet daemon callers discard failure. Corrupt fields can be skipped. Captured maxima can increase with observed values. They are not guaranteed original limits.
- The system bus service and interface are io.github.powercap.Daemon at /io/github/powercap/Daemon. SetLimitWatts takes d and returns empty, GetStatus returns a{sv}, GetBounds returns dd. sd-event serializes callbacks. Policy allows active users, with a five-second async authorization request and root fallback on setup failure. Auth requests reference the message and slot. Boolean reads use int and varargs promote bool to int. Status refreshes cached values while retaining earlier verification flags and uses any_enforced. Check drift between refreshes before treating it as trustworthy.
- The 15 s CLOCK_BOOTTIME timer rearms from the supplied tick. Two mock ticks rearmed, and a missing zone recovered. It reapplies even without drift and ignores rearm errors. login1 and the sleep hook offer separate resume paths. No proof of thermal protection precedence. Contrary to the handoff's profile non-goal, startup attempts SetProfile performance. Success unknown. It also tunes turbo, governor, frequency floor and EPP and attempts to make energy counters world-readable. Review the scope and permission changes before deployment.
- GTK creates a window per activation. The v1.1.2 sample fix is present. One in-flight task copies paths and the prior sample, performs sensor I/O and returns data to the originating context. The main callback commits the sample. A weak notification on the separate status request has a lifetime defect. Cancellation and missing data still need review. Bus acquisition is synchronous. The GUI chooses the first discovered non-Intel GPU. A sleeping label does not establish D3cold or zero power. No nvidia-smi is used, but generic hwmon scanning needs physical non-wake validation.
- Debian requests Meson 1.1+, GTK 4.12+, Adwaita 1.4+, systemd and D-Bus/Polkit runtime packages. Meson features auto-detect without equivalent GUI version floors. CI includes sanitizer, headless Wayland, metadata and package checks. Here desktop validation, XML parsing and shell syntax passed. No semantic AppStream validation. postinst attempts service start before its explicit state directory creation. prerm stops on removal, postrm purges saved state only on purge. No explicit restoration of old CPU settings or counter permissions was seen. Verify actual ownership, symlink targets, unit ordering and upgrade behavior in isolation. The live test script contains privileged writes and was only inspected.

See TEST_MATRIX.md for criteria and exclusions. Review all findings privately before preparing fixes. No compatibility claim extends beyond the fixtures.
