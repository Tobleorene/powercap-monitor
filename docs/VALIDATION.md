# Validation and evidence

**Disposition:** GO for documentation and release preparation, conditional on explicit acceptance or resolution of the session-based authorization policy before publication. Physical reference validation completed on 21 December 2026. Tested candidate: `b2fa81686d189d8a8dab52bb27fac7e8f6c0525b`.

## Software regression gate

Independent QA executed on production-identical `410f9e55dafaeddf7300a1f7d9a664275084bb7a`:

| Suite | Result |
|---|---:|
| Core | 67/67 |
| Virtual hardware matrix | 983/983 |
| Targeted acceptance (release) | 106/106 |
| Targeted acceptance (ASan/UBSan) | 106/106 |
| Generated scenarios (seed 412118) | 10,000/10,000 |
| Mutation testing | 5/5 killed |
| Persistence | 19/19 |
| Inventory | 8/8 |
| Recovery | 8/8 |
| Isolated D-Bus dispatch | 8/8 |
| GLib callback tests | 7/7 |

The independent runner used a private router with simulated authorization, not installed Polkit. Leak detection was disabled in that sanitizer runner. Archived CI covers real GTK/Weston and Valgrind. The final candidate changes only the recovery test's tuple-assignment defect and a test log; the original recovery traces were separately checked, and the developer reran supplemental suites successfully after the fix. CI [50753959954](https://github.com/Tobleorene/powercap-monitor/actions/runs/50753959954) passed on the final head. No claim that all independent suites were rerun anew on the test-only commit.

## Maintainer physical test

Erazer Deputy P60i; Intel Core i7-13620H (16 logical CPUs); Linux 7.3.0-15-generic; x86_64; dual MSR/MMIO package zones. Original recorded stock 100 W PL1, 115 W PL2, 150 W PL4. Local build and Debian package succeeded; Meson 3/3 including real GTK. Wayland and X11 test runs are evidenced separately.

| Scoped stage | Result |
|---|---|
| Baseline | PASS |
| Backup and rollback preparation | PASS (preparation only) |
| Strict build and local tests | PASS |
| Debian packaging | PASS |
| Install and legacy migration | PASS |
| Real D-Bus reads | PASS |
| Authorized cap changes | PASS |
| Persistence and daemon restart | PASS |
| 20/25/30 W full CPU workload | PASS |
| Suspend/resume | PASS (post-resume observation) |
| Reboot | PASS |
| Off-session Polkit denial | PASS (both methods; see security caveat) |
| RestoreStock | PASS (exact) |

### Load measurements

16 stress-ng CPU workers per run, combined nominal workload 95 seconds; 48/48 workers passed. All 120 recorded samples (90 under load) had valid daemon power, matching target/observed limits, two verified zones, full enforcement and no partial state. All 120 sampled RAPL snapshots matched the respective baseline. Figures are unweighted sample means, not independently metered or integrated energy.

| Target | Duration | Load samples | Mean power (all) | Mean excluding first | Peak power | Mean temp | Peak temp |
|---|---:|---:|---:|---:|---:|---:|---:|
| 20 W | 25 s | 24 | 19.736 W | 20.157 W | 21.495 W | 56.46 °C | 69 °C |
| 25 W | 45 s | 42 | 24.709 W | 25.158 W | 27.364 W | 64.67 °C | 77 °C |
| 30 W | 25 s | 24 | 29.045 W | 30.010 W | 30.561 W | 64.67 °C | 71 °C |

First-sample exclusion reduces the startup transient but does not establish a steady-state window. Observed brief excursions are reported, not hidden. Different durations and thermal conditions prevent controlled thermal comparisons. No RPM-based fan result is claimed.

## Limits

No physical gaming/combined GPU load, sustained thermal soak, actual package rollback, additional laptop/kernel families, deliberate physical backend loss or protective drift injection, independent wattmeter, uncapped performance comparison, exhaustive security assessment or stock-limit workload. Kernel suspend transition duration was not recorded. The physical scope covers 20–30 W, not the whole reported 15–115 W observed-default range. No universal compatibility claim follows from these tests.

## Evidence provenance

- [PR #2](https://github.com/Tobleorene/powercap-monitor/pull/2), [pinned source](https://github.com/Tobleorene/powercap-monitor/commit/b2fa81686d189d8a8dab52bb27fac7e8f6c0525b), [CI](https://github.com/Tobleorene/powercap-monitor/actions/runs/50753959954).
- `qa/QA_FINAL_FIX_NOTES.md`, `acceptance/`, `independent/`, `evidence/` and `qa/logs/final/` in the pinned source. Historical notes refer to earlier revisions.
- [Sanitized hardware validation summary](HARDWARE_VALIDATION.md) (public; raw evidence archive `PowerCap_Final_Hardware_Evidence.tar.gz` stays private).
- Maintainer-supplied `FINAL_REGRESSION_REPORT.md`, `FINAL_HARDWARE_VALIDATION_REPORT.md`, and `PowerCap_Final_Hardware_Evidence.tar.gz` (33 regular files; SHA-256 `bc771746eb36174c3dcb037e5116154b51075bbb5c7fcd284ef654fe20b2a630`). These may be retained privately; raw logs are not included in this documentation bundle.
- Recorded local binary package SHA-256 `748057a4b15daed009cd89735c8177b6314f84f7af9cebdc03e1928f3872ae28` (maintainer validation build, which predates the `1.2.0` metadata bump and was therefore named `powercap-monitor_1.1.2_amd64.deb`); package binary not in supplied evidence archive. The release-candidate `1.2.0` package is built by the CI packaging gate on the release-preparation commit; its checksum is recorded in `qa/QA_FINAL_FIX_NOTES.md`.

Documentation author reviewed the pinned source and evidence and recomputed the three power means from the CSVs. No new hardware execution or software suite execution was performed for documentation. See [security model](SECURITY_MODEL.md) for the unresolved policy choice.
