# PowerCap Monitor — Final Hardware Validation Report (sanitized summary)

> **Sanitization note:** this public summary redacts the maintainer username and kernel boot IDs. Raw logs, the evidence archive and session transcripts are retained privately by the maintainer and are not published. Integrity hashes below are provenance values, not log content.


**Decision: GO for documentation and release preparation; final release approval conditional on maintainer acceptance of the authorization policy.**

Date: 2026-12-21 | PR: [#2](https://github.com/Tobleorene/powercap-monitor/pull/2) | Tested source: `b2fa81686d189d8a8dab52bb27fac7e8f6c0525b`.

## 1. Scope and provenance

Maintainer: (username redacted). Hardware: Erazer Deputy P60i, Intel Core i7-13620H, 16 logical CPUs, Linux 7.3.0-15-generic, x86_64. Package metadata version at validation time: 1.1.2 (the maintainer's local validation build predated the `1.2.0` release-candidate metadata bump on PR #2). The maintainer performed the physical tests. The reviewer inspected the supplied archive, recomputed CSV statistics and compared raw RAPL snapshots; the reviewer did not independently operate the hardware or rerun the software suites in this review.

Evidence archive: `PowerCap_Final_Hardware_Evidence.tar.gz` (33 regular files). Gzip integrity check passed. SHA-256: `bc771746eb36174c3dcb037e5116154b51075bbb5c7fcd284ef654fe20b2a630`.

Recorded local package SHA-256: `748057a4b15daed009cd89735c8177b6314f84f7af9cebdc03e1928f3872ae28`. The binary package itself is not in the archive; the digest is recorded, not independently recomputed here. The tested commit is recorded in `hardware-evidence/tested-commit.txt`. Original release rollback package was downloaded and verified by the maintainer in the session transcript, but is not included in this archive.

## 2. Software gate context

Previous independent regression on production-identical commit `410f9e55dafaeddf7300a1f7d9a664275084bb7a` reported 106/106 targeted acceptance in each of release and sanitizer builds, 10,000/10,000 generated cases, 5/5 mutants killed, 19/19 persistence, 8/8 inventory, 8/8 recovery, 8/8 isolated D-Bus and 7/7 GLib callbacks. Recovery condition was checked against raw traces due to a tuple-assignment defect. Final commit fixes that test defect only (plus a log). Previously verified CI run [50753959954](https://github.com/Tobleorene/powercap-monitor/actions/runs/50753959954) succeeded; developer reported rerun of supplemental cases. These are prior software-gate results, not new executions in this hardware review.

Local Meson archive log independently supports 67 core checks, 983 virtual hardware matrix checks, native Wayland GTK test, 3/3 groups passed. The session transcript also records successful GCC 15.3.0 strict Debian packaging with FORTIFY_SOURCE=3 and GTK X11 testing.

## 3. Physical acceptance matrix

| Stage | Outcome | Evidence |
|---|---|---|
| Hardware baseline | PASS | cpu.txt, kernel.txt, baseline.json files; session transcript |
| Backup and rollback preparation | PASS (preparation only) | session transcript; old package checksum verified there |
| Local strict build and tests | PASS | local-meson-test.log; packaging transcript |
| Debian packaging | PASS | package.sha256, session transcript |
| Installation and legacy migration | PASS | per-zone stock values in post-reboot.log; installation transcript |
| Real system D-Bus read | PASS | post-reboot.log, telemetry_raw.log |
| Authorized power control | PASS | 20/25/30 W snapshots, session transcript |
| Persistence and daemon restart | PASS | journal entries in post-suspend.log, restart transcript |
| Full CPU workload at three targets | PASS | three timestamped evidence directories |
| Suspend/resume | PASS (observed post-resume state) | pre-suspend.log, post-suspend.log; kernel sleep duration not captured |
| Reboot | PASS | pre-reboot-id.log and post-reboot.log: distinct boot IDs; automatic 25 W enforcement |
| Off-session authorization | PASS | polkit-final-matrix.log and polkit-final-dbus.log; see caveat below |
| RestoreStock | PASS (exact) | restore-stock.log; subsequent 25 W state in polkit-final-dbus.log |

13/13 scoped stages met their defined functional/preparation criteria. This does not mean universal compatibility, complete security assurance or an exercised rollback.

## 4. Workload results (recomputed)

16 stress-ng CPU workers per run, 95 seconds nominal combined workload. Existing powersave governor retained. The monitor logs sampled daemon-reported package power and the maximum of available Intel coretemp package/core sensors; it does not provide an independent power meter.

| Target | Duration | All samples | Load samples | Mean load W | Mean excluding first load sample W | Peak W | Mean temp °C | Peak temp °C | Samples > target + 1 W |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 20 W | 25 s | 34 | 24 | 19.736413 | 20.156504 | 21.4948 | 56.4583 | 69 | 1 |
| 25 W | 45 s | 52 | 42 | 24.709398 | 25.158263 | 27.3637 | 64.6667 | 77 | 5 |
| 30 W | 25 s | 34 | 24 | 29.045361 | 30.009617 | 30.5606 | 64.6667 | 71 | 0 |

All 120 samples reported valid power, two of two verified zones, full enforcement, no partial status, requested and effective limits matching target. All 120 raw RAPL snapshots matched their respective run baseline exactly (including both package PL1/PL2 values, 150 W PL4, untouched core/uncore/PSys). All three workloads completed, 48/48 stress-ng workers passed, no reported worker failures. All summaries show completed=true and no issues. Initial sample exclusion is explicitly a descriptive approximation, not a steady-state guarantee; means are unweighted sample means, not integrated energy. Short excursions above target were observed, not evidence of a strict instantaneous cap. Different run durations and thermal conditions prevent controlled thermal comparisons. Fan behavior was a maintainer observation, not measured RPM evidence.

Evidence directories: `20261221_100915` (20 W), `20261221_100450` (25 W), `20261221_100831` (30 W), under hardware-evidence/.

## 5. Recovery and authorization

Reboot: the boot ID changed between runs (`<boot-id-A>` → `<boot-id-B>`, values redacted); daemon active/enabled and journal recorded automatic 25 W enforcement. Suspend: 25 W held after resume and journal shows reapplication without daemon PID change; kernel suspend transition log is not included.

RestoreStock: reply `s "exact"`, exit 0; both package zones read 100 W PL1 and 115 W PL2, PL4 remained 150 W, persisted target 0, Enforcing=false. These values match recorded stock, not an independent factory specification. Subsequent final authorization log shows return to 25 W.

Authorization policy: installed actions use allow_any=no, allow_inactive=no, allow_active=yes.

| Context | Set-limit action pkcheck | Restore-stock action pkcheck |
|---|---|---|
| Active maintainer | allowed | allowed |
| sudo -u nobody inside active user's cgroup | allowed | allowed |
| nobody in transient system.slice service | denied | denied |

Actual D-Bus calls to both write methods from the off-session service returned `not authorized`, exit 1. Before/after state file SHA-256 identical: `e0f0dd4c8df428152067467bf1cea0baf69ccd7983c15b60da3d677f3625803b`. All ten observed sysfs constraint values identical before/after; final state 25 W, 2/2 verified, Enforcing=true. This establishes no observed persistent or sampled hardware change, not a syscall-level proof of zero writes.

**Security caveat:** initial sudo -u nobody D-Bus SetLimitWatts succeeded, changed both package limits from 25 to 20 W and persisted the target. Direct pkcheck reproduced authorization within the active user's cgroup. The maintainer had already used administrative sudo to create this context; this alone does not demonstrate an unprivileged escalation or daemon bypass. It nevertheless establishes that the current policy does not require caller UID to equal the session owner. Do not describe it as owner-only authorization. If owner-only semantics are required, treat this as an unresolved release requirement, implement a narrowly scoped policy fix and retest. Off-session denial is verified for both write methods; active-context different-UID RestoreStock was queried via pkcheck, not executed. Remote/inactive graphical sessions and other authorization contexts were not exhaustively tested.

## 6. Remaining limitations and release disposition

Not run: gaming or combined CPU/GPU workload, sustained thermal soak, physical rollback, other laptop/CPU/kernel combinations, deliberate firmware drift or backend removal on physical hardware, exhaustive security audit. No independent wattmeter, fan RPM comparison or uncapped workload control. The snapshot comparison cannot detect transient changes between samples. Bounds 15–115 W reported with observed-default source; testing covers 20–30 W, not the entire range. No physical high-load test at stock limits.

Proceed with documentation and release preparation for the tested revision. Preserve the authorization caveat and scope limitations in release documentation; obtain explicit maintainer policy acceptance or resolve it before stable publication. No new broad QA round is indicated by these results. Do not merge or publish solely on the basis of the 13/13 count. No repository changes were made by the reviewer.

Last evidenced machine state: 25 W requested/effective, dual-zone enforcement, PL4 150 W.
