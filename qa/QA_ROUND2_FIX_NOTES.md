# QA Round 2 — fix notes (PR #2 branch `vibe/qa-fixes-fb162d`)

Reviewed commit before this round: `84df7f6`. Round-2 changes are in the commit
after it on this branch. Original round-1 evidence (`qa/logs/*.md` baseline,
`fixed.md`) is preserved unmodified; round-2 harness re-run is `qa/logs/fixed2.md`;
local gate log is `qa/logs/round2-local.md`.

## QA2-01 (P0) Protective power limits — ceiling semantics
- New `pc_rapl_enforce_ceiling()` (pc_rapl.c): the configured cap is an upper
  **ceiling**. Per required zone it re-reads the current PL1; if the current
  value is *below* the target by more than the read-back tolerance, that lower
  value is preserved (verify = `external-limit`, counted in `preserved`), never
  raised. Zones above the ceiling are pulled back down. Used by all automatic
  paths: watchdog, startup, resume (`reapply_limit`). Explicit `SetLimitWatts`
  and `RestoreStock` still apply the exact requested values (user intent).
- Watchdog logs "external protective limit detected … preserving lower limit"
  when this happens. Hardware protection is never disabled.
- Regression: `test_qa2_regressions` q2-ceiling (40 W external preserved +
  100 W zone pulled to 65 W ceiling, PL4 untouched).

## QA2-02 (P0) Partial application — preflight
- `pc_rapl_apply_cap` now preflights **every** required zone: both constraint
  attributes must pass a fresh `access(W_OK)` check **before any write**.
  Any failure → zero writes, that zone marked `read-only`, return false.
  Sequential sysfs writes are not atomic and are no longer attempted partially.
- Recovery (watchdog) uses ceiling enforcement, so it never overrides a newly
  imposed protective limit either.
- Dual-backend with ambiguous/missing names: such a zone is not "required"
  (`names_ok` false); the unambiguous backend still enforces. Regression:
  q2-preflight, q2-ambig.
- Harness residual: R02/R03/R04/R05/R13 now show writes 0 (preflight abort)
  instead of partial writes — intended behavior change.

## QA2-03 (P1) Unsupported power ceilings
- `pc_rapl_bounds` returns **false** when no sane ceiling candidate exists
  (`max_power_uw`, `constraint_N_max_power_uw`, persisted stock PL1/PL2).
  PL4 is only a cap, never evidence of a supported sustained PL1. The generic
  150 W fallback is gone from the write path; `pc_rapl_max_watts/min_watts`
  return 0.0 when unknown.
- `pc_rapl_apply_cap` / `enforce_ceiling` / `restore_stock` refuse (false, no
  writes) when bounds are unknown.
- R11/B04 re-evaluated: with daemon-style stock stamping the supported ceiling
  is 115 W, so 65 W applies as 65 W (not clamped to an observed 40 W reading);
  without any reliable bound the apply refuses. Covered by q2-unknown/q2-common
  and updated `test_broken_bounds` brokenall case.

## QA2-04 (P1) Sticky drift state
- `drift_seen` is now *current* drift only: the watchdog clears it on every
  clean tick, so a verified recovery clears the reported condition. GetStatus
  `Verify` reflects the worst current zone state, not history.
- Regression: harness W05 (drift flag = 1 on the drifting tick, files restored);
  matrix drift checks unchanged.

## QA2-05 (P1) Incorrect enforcement status
- `method_get_status` always re-scans fresh and computes: `RequestedWatts`,
  `EffectiveWatts`, `VerifiedZones`/`RequiredZones`, `Partial`, and
  `Enforcing = have_limit && required>0 && verified==required`. No stale cached
  verify flags are trusted for Enforcing.
- Regression: covered via fresh-scan semantics + harness A/W rows.

## QA2-06 (P1) RestoreStock correctness
- Per-zone stock (`zone->stock_pl1/pl2_uw`) is preferred over the global value;
  bounds-unknown zones refuse. The daemon logs exact per-zone PL1/PL2 and marks
  `(clamped to zone bounds)` — no claim of exact restoration when clamped or
  partial (partial → `Error.Locked`).
- Persistence failure: replies `Error.Persist`; the old `limit.conf` remains, so
  a restart re-applies the previously persisted cap (documented, logged).
- Regression: q2-stock (per-zone stock used; 200 W stock clamped to PL4 150 W
  and detectable via read-back).

## QA2-07 (P1) Startup side effects / least-privilege telemetry
- `startup_tuning` (turbo/boost/governor/EPP/min-floor) and the GNOME
  power-profile call now run **only when a cap is configured** (`have_limit`).
- The `chmod 0444` on `energy_uj`/`max_energy_range_uj` is removed. The GUI no
  longer reads RAPL counters at all: the daemon computes package power
  (`update_power_sample`, wraparound-safe via `pc_energy_power_w`) and exposes
  it as `PowerWatts` in GetStatus; the GUI renders that on the power row.
- Regression: test_ui polls must report no local power (`have_power == 0`).

## QA2-08 (P2) Consistent advertised bounds
- New `pc_rapl_system_bounds()` = intersection of validated per-zone bounds over
  all required zones (false if unknown/empty). Used by `apply_cap`,
  `enforce_ceiling`, `method_get_bounds` (else `Error.UnknownBounds`), and
  GetStatus `MinWatts`/`MaxWatts` (0/0 when unknown) — the GUI slider consumes
  the same values. Regression: q2-common.

## QA2-09 (P2) Energy counter validation
- `pc_energy_power_w` rejects non-finite intervals, any sample outside
  `[0, max_energy_range_uj]` when the range is known, and deltas above the
  range (single-wrap model). Limitation documented in-source: a counter reset
  or multiple wraps within one interval are indistinguishable from a small
  delta. Regression: updated amd-telemetry energy case (out-of-range samples
  now −1; in-range 10 W case added) + q2 energy checks.

## Changed test expectations (all justified above)
- `test_broken_bounds` brokenall: bounds now unknown → `pc_rapl_bounds` false,
  `max_watts` 0.0, apply refuses with zero writes (QA2-03).
- `test_amd_telemetry` energy case: out-of-range counter samples now −1; added
  in-range 10 W wrap check (QA2-09).
- `test_ui.c` telemetry regression: GUI no longer reads RAPL energy; two polls
  must complete with `have_power == 0` (QA2-07).
- Everything else in `tests/test_matrix.c` remains additive-only from round 1.

## Harness re-run (round 2): 82/91 pass (`qa/logs/fixed2.md`)
Residual 9: R02 R03 R04 R05 R13 (preflight: zero writes on partial — QA2-02),
R11 B04 (stock-stamped supported ceiling — QA2-03), W01 W03 (drift-gated writes —
QA2-01), W05 (drift flag = current drift — QA2-04). All encode intended new
semantics; files/rc are correct in each.

## Local gates (qa/logs/round2-local.md)
meson test 67 + 373 OK; ASan+UBSan OK; strict `-Werror … -D_FORTIFY_SOURCE=3`
OK; daemon stub `-fsyntax-only` OK; `-fanalyzer` clean; cppcheck OK.
**Not local:** real libsystemd/GTK builds, weston UI test, Valgrind, lintian —
CI on the PR (see CI results in PR). Stub syntax checks are NOT integration
builds and are not claimed as such.

## CI round-2 failure on 27bcc27 (run 50598132581): root cause + fix (test-only)

**Symptom.** `hw-matrix` failed 7/373 checks in CI only:
`test_matrix.c:1417,1418,1419,1452,1455,1524,1526` (log preserved at
`qa/logs/round2-ci-ordering/ci-run-50598132581-failed.log`). All 7 are in the
new dual-zone `test_qa2_regressions` blocks (q2-ambig, q2-ceiling, q2-stock).

**Root cause.** `pc_rapl_scan()` enumerates `class/powercap` with raw
`readdir()`, whose order is filesystem-dependent. The new q2 tests assumed
scan order `zones[0]=intel-rapl:0, zones[1]=intel-rapl-mmio:0` (true on the
local sandbox fuse fs); the GitHub ubuntu-24.04 runner's fs returns
`intel-rapl-mmio:0` first, so the index-based assertions and the per-zone
stock assignments targeted the wrong zones. Production behavior is NOT
affected: every dual-zone code path in `pc_rapl.c` iterates all zones, and
telemetry zone choice is score-based (MSR+energy), not order-based.

**Proof (local reproduction).** An `LD_PRELOAD` shim reversing `readdir64()`
order (test-only aid, not committed) reproduces the CI failure exactly:
- old test file (`git show 27bcc27:tests/test_matrix.c`) + reversed readdir →
  **7/373 FAILED at the same lines 1417/1418/1419/1452/1455/1524/1526**
  (`qa/logs/round2-ci-ordering/local-repro-old-reversed-readdir.log`)
- fixed test file + reversed readdir → **379/379 OK**
  (`local-fixed-reversed-readdir.log`); normal order → 379/379 OK
  (`local-fixed-normal-order.log`)

**Fix.** Test-only: new helper `zone_by_entry()` in `tests/test_matrix.c`
locates a scanned zone by its sysfs entry path (`z->dir` strcmp) instead of
assuming index order; the three q2 dual-zone blocks now use it. No production
source changed; the 91-test baseline and all round-1/round-2 semantics are
untouched. Check count 373 → 379 (6 new `zone_by_entry != NULL` guards).

**Local gates after fix:** `meson test` 67 unit + 379 matrix OK
(`local-meson-testlog.txt`); ASan+UBSan build + tests OK
(`local-asan-ubsan.log`).

Follow-up hardening in the same commit: the `zone_by_entry()` NULL guards use
an explicit `if (z == NULL) z = &sys.zones[0];` fallback after the recording
`CHECK`, so CI's `cppcheck --enable=all --error-exitcode=1` gate stays clean
(`nullPointerRedundantCheck`); both CI cppcheck invocations pass locally
(rc=0), as do `meson test` (379 matrix checks, normal AND reversed readdir
order) and the ASan+UBSan suite.

Follow-up: CI run 50598989602 failed only the cppcheck gate — the runner's
newer cppcheck flags `constVariablePointer` on the read-only q2 lookups
(evidence: `qa/logs/round2-ci-ordering/ci-run-50598989602-failed-cppcheck.log`).
Fixed by declaring those `const pc_rapl_zone *` (q2-ambig, q2-ceiling); the
q2-stock block keeps mutable pointers (it writes stock values). Re-verified:
meson 379/379 in normal AND reversed readdir order, local cppcheck clean.
