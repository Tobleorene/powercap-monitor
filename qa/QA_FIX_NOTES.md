# Fix notes for the v1.1.2 QA audit (branch `vibe/qa-fixes-fb162d`)

Base: c29e882 (v1.1.2). Original evidence in `qa/` is preserved unmodified
(`qa/logs/*.md` are the failing baseline; `qa/logs/fixed.md` is the harness
re-run against this branch: 86/91 pass, see residuals below).

## Finding → fix mapping

| ID | Fix | Regression coverage |
|---|---|---|
| P0-1 peak write via name-less fallback | `pc_rapl_refresh` records `names_ok` (unique long+short names); fallback indices are read-only; `is_control` requires `names_ok && w_long && w_short`; `pc_rapl_apply_cap`/`restore_stock` never write unnamed indices | `test_qa_regressions` qa-nonames (reversed, no names: rc fail, peak untouched) |
| P0-2 false enforcement on partial failure | apply requires every named zone to have both writes + fresh read-backs within tolerance; zone with unwritable long is skipped whole (no partial zone writes); `any_applied && !any_required_failed` | qa-partial, qa-lockedshort; harness R02/R03/R13/R04/R05 now fail the apply with correct files |
| P0-3 rejected target becomes active | `reply_set_limit` no longer assigns `current_limit_w` before apply; committed target only on success | harness W03: cache stays 25.000000 after failed 65 W |
| P1-1 per-zone limits / shrinking ceiling | target clamped into the intersection of all named zones' bounds; bounds candidates no longer include current PL1/PL2 (stock stamps + max_power_uw/c0/c1 + PL4 cap) | qa-interval (65 W → 40 W on both zones, reported 40), qa-noshrink |
| P1-2 implicit settings at boot/resume | boot no longer adopts observed PL1 as a limit; no state file written when no cap configured; watchdog/resume gated on `have_limit` | harness F13 (files untouched, saved False), W04 |
| P1-3 lost persistence | `pc_state_save` result checked; SetLimitWatts replies `...Error.Persist` when the apply succeeded but state could not be saved; watchdog logs it | harness F12 (rc -1, saved False) |
| P1-4 ambiguous control eligibility | `constraint_index_for` counts matches; duplicate role names → unresolved → not control; both attributes must be writable | qa-dupnames, qa-lockedshort |
| P2-1 invalid watts conversion | `apply_cap` rejects non-finite / <= 0 / > 1e6 W before the cast (no more float-cast-overflow) | qa-invalid (0, -1, NaN, inf, 1e300 all rejected, no writes) |
| P2-2 invalid power math | `pc_energy_power_w` rejects non-finite dt and deltas above the known range; wrap path still validates prev | E09/E10 pass; qa energy checks in matrix |
| P2-3 unproven D3cold / "0 W" label | D3cold now requires `power/state == D3cold`; runtime_status alone → unknown; GUI label no longer claims 0 W | qa-gpu; test_d3cold_guard/test_amd_* updated |
| P2-4 weak state validation | `pc_state_load` rejects duplicate keys (outputs zeroed) and out-of-range values | qa-state (F05/F07/F08) |
| P0-4 pending callback lifetime | `refresh_status` payload is a `GWeakRef` owned by the completion callback; `on_status_ready` acquires a strong ref, clears + frees exactly once on every path | weston UI test in CI (close-while-pending) |
| P1-5 Stock preset | new `RestoreStock` D-Bus method (polkit `io.github.powercap.daemon.restore-stock`) writes persisted stock PL1/PL2 per zone with read-back, never peak; GUI Stock button calls it; GetStatus exposes StockPL1Watts/StockPL2Watts | qa-restore |
| P2-5 stale/zero rows | telemetry rows fall back to "—" when a sensor disappears; freq shows "—" when no policies | UI code (CI weston test) |
| P2-6 invisible apply errors | apply/preset calls have completion callbacks: error → toast with the D-Bus error + status refresh | UI code (CI weston test) |
| P3-1 version drift | `--version` prints meson project version via `-DPC_VERSION_STRING` | build-time |
| Suspected #1 watchdog rewrite | watchdog writes only on actual drift (or first apply), never on an idle tick | harness W01/W03 now show reduced write counts (intended) |

## Residual harness diffs (expectations encode the pre-fix semantics)

- R11, B04: harness fixtures derive the ceiling from *current* PL readings; the
  fix (per P1-1) uses supported bounds only. Covered correctly by
  `qa-interval`/`qa-noshrink` in `tests/test_matrix.c` with explicit max/stock.
- W01, W03: expected write counts assume the unconditional 15 s rewrite; the fix
  writes only on drift. Files/rc/cache all match.
- R13: only the `cache` field differs — the failed first apply no longer
  poisons `current_limit_w` (that is the P0-3 fix).

## Local gates on this branch

meson test 67 + 334 checks OK (incl. new `test_qa_regressions`), ASan+UBSan OK,
strict `-Werror -Wconversion -Wformat-truncation=2 -D_FORTIFY_SOURCE=3` OK,
daemon stub syntax check OK, `-fanalyzer` clean, cppcheck (daemon+gui) OK,
polkit policy XML parses. GUI compiles only with GTK headers (CI).

Not done here (per instructions): no merge to main, no tag/release, no push.
