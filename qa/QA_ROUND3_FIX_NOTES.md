# QA Round 3 — fix notes (PR #2 branch `vibe/qa-fixes-fb162d`)

Reviewed commit before this round: `b14b2464b36d5bce67e94985f6dbddd827671d15`
(CI run 50599182686 confirmed green). Round-3 changes are the commit(s) after
it on this branch. All reproduction/regression used isolated virtual sysfs
under `POWERCAP_SYSFS_ROOT`; no real power limits were written and no hardware
protections were touched. PR #2 remains a DRAFT; no merge, tag or release.
Baseline and round-1/2 evidence are preserved unmodified under `qa/logs/`.

Local gate logs for this round: `qa/logs/round3/` (meson, ASan+UBSan,
matrix in normal AND reversed readdir order, daemon stub syntax, both
cppcheck CI invocations, bash -n). Real libsystemd/GTK builds, weston UI
test, Valgrind and lintian run in PR CI on the final commit.

## Q3-01 (P0) Automatic enforcement never raises a limit
- `pc_rapl_enforce_ceiling_ex()` rewritten (`src/core/pc_rapl.c`): per required
  zone, both constraint attributes are handled **independently** from fresh
  readings. A valid lower current limit is preserved (no write, counted in
  `preserved`, zone = `external-limit`); an already-compliant attribute
  (within ±1 W) is not rewritten; only values above the ceiling are lowered.
  Unreadable/uncertain readings and ambiguous/gone zones are refused with
  zero writes. A ceiling below the supported minimum is reported as
  inability (`false`, `applied=0`) — never clamped upward. Explicit
  `SetLimitWatts`/`RestoreStock` remain absolute requests; in-source comment
  documents that an explicit increase cannot be established as safe from the
  request alone, and that no claim is made about concurrent firmware changes
  between read and write.
- `pc_rapl_check_drift()` now flags only limits RAISED above the enforced
  ceiling (both constraints checked; a disappeared required zone counts as
  drift). Persistent lower external limits are compliant, not drift.
- Watchdog (`watchdog_cb`) sets `drift_seen` per current tick (no longer
  sticky); clean ticks perform zero writes.
- Tests (`test_qa3_regressions`, tests/test_matrix.c): fixtures 65/20, 20/65,
  64.5/65 under a 65 W ceiling (preserved / no writes / within-tolerance
  no-raise), below-minimum ceiling, missing reading, two clean ticks with
  `pc_rapl_write_count()==0`, persistent lower external limit (no drift, no
  writes) vs raised limit (drift + lowered). PL4 asserted untouched.
  Result: pass (559/559 matrix checks).

## Q3-02 (P1) Fresh status verifies hardware
- New `pc_status_compute()` (`src/core/pc_rapl.c`): derives status from a
  fresh scan's valid readings of BOTH constraints in every required zone.
  States: `unavailable` (scan failed/zone gone/readings invalid — stale
  caches are never reported as current), `ambiguous`, `read-only`,
  `drift-detected` (above ceiling), `external-limit` (valid lower, compliant),
  `applied`. Configured ceiling (`ceiling_uw`) is separate from observed
  per-zone limits; `effective_uw` = observed binding PL1 (min over required
  zones), 0 when unknown.
- Daemon `method_get_status` now calls it on a fresh scan and marshals
  `Enforcing`, `Partial`, `VerifiedZones`/`RequiredZones`, `EffectiveWatts`
  (observed), `Verify`, `ZoneStatus`, `BoundsSource`. On scan failure it
  reports `unavailable` instead of falling back to the cached `st->rapl`.
- Tests invoke the actual status logic: dual apply → verified 2/2 enforcing;
  one mismatch → partial + drift; lower limits → external 2/2 enforcing;
  zones gone with stale APPLIED cache + scan_ok=false → unavailable, not
  enforcing; no active cap → not enforcing. GUI consumption tested in
  `tests/test_ui.c` via `powercap_window_apply_status_variant()`.
  Result: pass.

## Q3-03 (P0) Required backend identity and partial writes
- Zones are classified (`pc_zone_role`): `TELEMETRY_ONLY` only when the zone
  has NO constraint power-limit attributes at all; `REQUIRED` when names
  resolve and both attributes are writable; `AMBIGUOUS` when control-shaped
  but names unresolvable; `UNAVAILABLE` when control-shaped but not writable.
  `pc_zone_required()` = everything not positively telemetry-only, so an
  unknown backend never silently disappears from the required set.
- `pc_rapl_apply_cap_ex()` preflights all required zones (present, unambiguous,
  writable) before any write — zero-write guarantee for preflight-detectable
  failures — then performs sequential writes with read-back and reports
  `partial=true` when writes happened but the result is not clean
  (access(W_OK) cannot guarantee the kernel write: simulated with
  `/dev/full` (write fails after preflight) and `/dev/null` (read-back
  fails)). Daemon replies `io.github.powercap.Error.Partial` in that case.
  Recovery (watchdog) uses the ceiling path, which never raises a protective
  limit. Zone disappearance is detected both at preflight and mid-apply.
- Changed expectation (justified): q2-ambig previously expected success with
  an ambiguous MMIO silently skipped; it now expects failure with zero writes
  and `ambiguous` verify. A genuine single supported backend plus a
  telemetry-only zone still succeeds. Locked-zone apply now reports
  `applied=0` (honest: nothing applied) instead of the clamped target.
  Result: pass.

## Q3-04 (P1) Per-zone stock persistence and honest bounds
- State file extended with per-zone lines `zone.<id>.pl1_uw/pl2_uw`
  (`<id>` = sysfs entry basename, e.g. `intel-rapl:0`);
  `pc_state_save_zones`/`pc_state_load_zones` (duplicate/corrupt files
  rejected); legacy 4-key format still written/read for compatibility.
  Daemon startup captures per-zone observed stock (`pc_stock_capture`),
  max-merges with persisted per-zone values (`pc_stock_merge`), and stamps
  scanned zones by id (`scan_with_stock`). RestoreStock requires a persisted
  value per required zone and logs clamped zones as clamped.
- Bounds carry provenance (`pc_bounds`): firmware-advertised maxes
  (`max_power_uw`, `constraint_*_max_power_uw`) = `firmware`; persisted stock
  PL1/PL2 only ever labelled `observed-default` — never treated as proof of a
  supported sustained PL1; current PL readings are never candidates; PL4
  only caps. Contradictory minimum (min >= max) → bounds unknown (refuse);
  the `max/2` substitution is gone. `GetStatus` exposes `BoundsSource`.
- R11 provenance: the harness's 40 W is an observed current reading, not a
  hardware spec (see qa/QA_REPORT.md); with stock stamped, the ceiling is
  the observed 100 W (labelled OBSERVED) — R11's "40 W ceiling" expectation is
  not a hardware bound and is documented as such; B04 remains PASS.
- Tests: provenance fixtures (firmware 40 W wins label; observed 100 W
  labelled), contradictory-min refusal, per-zone save/load roundtrip with
  distinct defaults, legacy reader on the new format, per-zone restore
  (MSR→100/115 W, MMIO clamped to its own 40 W), persistence failure (chmod
  0555 state dir → save fails; restart reads last good file), corrupt dup
  rejected. Result: pass.

## Q3-05 Telemetry validity
- `pc_power_sample` (`src/core/pc_energy.c`): `valid` only after two valid
  samples of the same source/range; reset when the zone disappears, the
  counter range changes, or explicitly (resume). Non-finite results rejected.
- Daemon marshals `PowerWatts` + `PowerValid`; `sleep_signal_cb` resets the
  sample on resume. GUI (`window.c`) shows `—` unless `PowerValid` is true —
  never 0 W or a stale reading. Verified at D-Bus-payload level in
  `tests/test_ui.c` (`powercap_window_apply_status_variant`): invalid → `—`,
  valid 12.5 → `12.5 W`, later invalid → `—` again (stale cleared).
  Result: pass (CI weston `G_DEBUG=fatal-criticals` on the final commit).

## Q3-06 Bookkeeping
- This file is the versioned round-3 acceptance record; actual counts reported
  honestly (matrix suite is 559 checks after round 3, was 379 after round 2;
  harness round-2 re-run remains 82/91 with the 9 residuals documented in
  QA_ROUND2_FIX_NOTES.md — not re-described as 91/91). W05 is now covered by a
  precise assertion: drift is current-tick state derived from fresh readings
  (`pc_status_compute` worst), and clears after verified recovery
  (q3-extlower / q3-status cases). Filesystem-order-independent tests kept:
  all dual-zone assertions use `zone_by_entry`; re-run under a reversed
  `readdir64` LD_PRELOAD shim: 559/559 pass (`qa/logs/round3/matrix-reversed-readdir.log`).

## Explicitly not done / blocked
- No live hardware tests (require separate human approval; a controlled
  physical validation remains necessary before a stable release — green CI
  alone is not physical validation).
- Daemon D-Bus method bodies are exercised through the shared core functions
  they call (`pc_status_compute`, `pc_power_sample_update`, `*_ex` variants);
  the real libsystemd build of the daemon runs in CI. Stub syntax checks are
  not claimed as integration builds.

## CI follow-up on 6ebd439 (run 50613180687)

The cppcheck gate (`--enable=all --error-exitcode=1`) failed because the
single monolithic `test_qa3_regressions` tripped cppcheck's ValueFlow
complexity limit (`checkLevelNormal` is an emitted diagnostic there).
Fixed by splitting it into five focused functions (`test_qa3_ceiling`,
`test_qa3_status`, `test_qa3_partial`, `test_qa3_stock`, `test_qa3_power`)
plus `nullPointerRedundantCheck`-clean NULL guards in the new lookups —
same pattern as the round-2 fix. Re-verified locally: meson 559/559 OK,
559/559 under reversed readdir order, both cppcheck invocations clean
(logs refreshed in `qa/logs/round3/`; failed CI log preserved as
`ci-run-50613180687-failed-cppcheck.log`).

## Final handoff

- Final commit on `vibe/qa-fixes-fb162d`: `766be61` (full SHA via `git rev-parse HEAD`).
- CI on the final commit: run **50613540752** — SUCCESS
  https://github.com/Tobleorene/powercap-monitor/actions/runs/50613540752
  (all gates incl. real libsystemd/GTK build, weston headless UI with
  `G_DEBUG=fatal-criticals`, ASan/UBSan, Valgrind, both cppcheck
  invocations, shellcheck, lintian, dpkg + apt smoke).
- PR #2 remains a DRAFT: https://github.com/Tobleorene/powercap-monitor/pull/2
  No merge, tag, or release performed. History preserved (bb7eb97, 84df7f6,
  27bcc27, 94d1fa7, b14b246, 6ebd439, 766be61).
- Blocked/explicitly-not-done: see "Explicitly not done / blocked" above
  (no live hardware tests without separate human approval).
