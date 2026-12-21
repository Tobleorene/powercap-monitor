# QA Round 4 — fix notes (PR #2 branch `vibe/qa-fixes-fb162d`)

Reviewed baseline: `412b118fd32eacaf0bb6c021c98bf0045cc50d6e` (Round 4
independent acceptance: 86/106 targeted PASS, 20 FAIL; 6,194/10,000 generated;
4/7 UI doubles; 5/5 mutants killed). Round-4 changes are the commit(s) after
it on this branch. All testing used isolated virtual sysfs as an ordinary
user; no real power limits were written and no host protections, services or
permissions were touched. PR #2 remains a DRAFT — no merge, tag or release.
Baseline evidence is preserved unmodified in `acceptance/logs/baseline/`
(extracted verbatim from the supplied Round-4 archive) and in
`acceptance/README.md`-documented form; fresh logs in `qa/logs/round4/` and
`acceptance/logs/`.

The reusable independent acceptance suite is committed under `acceptance/`
(extracted verbatim from the supplied Markdown; two documented harness-only
tweaks: `extract.py` also extracts the new `inventory_missing` helper, and
`bridge.h`'s reply mock is variadic because `RestoreStock` now replies
`"s"` with exact/clamped). No generated binaries are committed.

## R4-01 (Critical, H3) — stale constraint readings: S0–S2, S8, G3/G4
- `pc_rapl_refresh()` now invalidates **every** reading (pl1/pl2/pl4 + their
  values, min/max metadata) *before* re-reading; each constraint gets its own
  validity flag (`pl1_valid`/`pl2_valid`/`pl4_valid`). A failed or malformed
  read leaves the field invalid — a stale cached value can never be mistaken
  for fresh.
- `pc_rapl_enforce_ceiling_ex()` refuses (zero writes) when either required
  constraint reading is invalid; `pc_rapl_check_drift()` and
  `pc_status_compute()` use the validity flags. Automatic paths never write on
  uncertain state; no atomicity is claimed against concurrent firmware.
- Result: S0–S2, S8 PASS; generated seed-412118 corpus **10,000/10,000 PASS**
  (was 6,194; the 3,806 fault-heavy failures — including 976 PL1 increases —
  are all fixed). Upstream `test_qa4_validity` covers corrupt + chmod-0000
  reads, refusal, zero writes, and status-unavailable.

## R4-02 (Critical, H2) — required backend identity: I2/I3/I10/I11/I12
- The daemon keeps a known-required **identity inventory** (`known_req`,
  sysfs entry basenames), updated on every scan and seeded from persisted
  `zone.*` entries at boot. `pc_status_compute_inv()` takes the list of
  missing known members: they stay in `RequiredZones` as `unavailable`, so
  RequiredZones never shrinks (2→1 bug fixed) and full enforcement is never
  claimed while a known member is absent (Enforcing=0, Partial=1).
- Explicit `SetLimitWatts`/`RestoreStock` are refused with
  `io.github.powercap.Error.Unavailable` — zero writes, no target persistence —
  while the inventory is incomplete (I3). Genuine single-backend and
  telemetry-only systems are unaffected (inventory starts empty; Z0/Z1/Z6
  still PASS). Reappearance reconciles by identity (I4/I5 PASS).
- Result: I2, I3, I10, I11, I12 PASS; mutation M3 (verified==required weakened)
  now kills I2/I4/I6/I8/I11/I12 as well.

## R4-03 (Critical, H4) — stock identity and durable state: K3–K5, K12
- `pc_stock_merge_offline()` unions persisted snapshots of **offline** zones
  into the live list, and the boot path saves them back — a restart with a
  missing backend retains its snapshot (K3: kept=1, stocks=2) and a returning
  zone recovers **its own** stock (K4: mmio=40/50).
- `stocks_per_zone` is true whenever per-zone snapshots exist; in that mode an
  unmatched zone gets stock 0 and restore refuses before any write (K5:
  ok=-1, pkg stays 30/35, writes=0). Legacy files (no `zone.*`) still seed
  from the global values (K7 PASS).
- Both state loaders are now **transactional**: parse into temporaries,
  validate completely (duplicates, malformed ids, ranges), commit only on
  success, zero all outputs on failure; every boot/reapply caller checks the
  return code and distinguishes absent / invalid / valid-no-cap / valid-cap.
  K12 PASS (corrupt duplicate target ignored, no writes, no limit).
- Result: K3, K4, K5, K12 PASS; K1/K2/K6/K7/K8 unchanged PASS.

## R4-04 (Critical/High) — restore preflight and partial reporting: K9–K11, P31
- `pc_rapl_restore_stock_ex()` uses the same complete required-set preflight
  as SetLimit (present, unambiguous, writable, bounds known, matched stock)
  with zero writes on preflight failure; post-preflight write failures set
  `partial` → daemon replies `Error.Partial` (K9), not Locked. On any restore
  failure the committed and persisted target are preserved (K10/K11: target=25,
  saved=25000000, zero writes).
- `SetLimitWatts` partial reply now reports the real count of zones that
  verified (`cap applied to %d zone(s)`, P31: reported=1).
- RestoreStock reply signature is now `"s"`: `exact` vs `clamped` is
  client-visible, not only in logs (K8 contract test added in
  `test_qa4_restore`).
- Result: P31, K9, K10, K11 PASS; P10–P34, K1/K2/K7 unchanged PASS.

## R4-05 (Medium, H1) — energy source identity: T1/T2/T11, T3
- `pc_power_sample` is keyed by stable source identity (sysfs dir) **and** slot
  **and** counter range. Different backend/package at the same slot (T1/T2),
  same source at a different slot (T3), range change (T12), source loss
  (T13), resume — all invalidate and re-prime. Same identity at the same
  slot continues correctly (T0: valid=1 W=25). Valid zero power stays
  distinguishable from missing. Result: T0–T13 all PASS.

## R4-06 (Medium) — GUI producer and validity: U1–U7
- The daemon GetStatus payload is the single producer of the CPU power row.
  `powercap_window_on_telemetry()` no longer touches it (U5). Every status
  payload decides the display: `PowerValid=true` + finite nonnegative value →
  value; absent/invalid fields → `—` (U6: no invented 0.0 W; U7: no stale
  text). U1–U4 unchanged PASS.
- Real headless GTK coverage: `tests/test_ui.c` now exercises both callback
  orders (telemetry→status and status→telemetry), missing `PowerValid`, and
  payloads without power fields, asserting the row text each time; runs in CI
  under weston with `G_DEBUG=fatal-criticals`. The supplied GLib
  widget-double harness (`acceptance/ui.c`) is **BLOCKED locally** (no
  libglib-2.0.so.0 in this sandbox; link fails) — reported, not claimed.

## R4-07 (H5) — bound policy: characterization only, unchanged
B3–B5/B8–B9 still PASS under the existing provenance-labelled policy. No
hardware maxima are claimed; no new universal watt limits invented; PL4 is
never used to authorize a PL1 increase; observed stock is labelled
`observed-default`, never `firmware`. Physical validation remains a separate
maintainer gate. No contract changed.

## Test and integration results (this branch)
- Upstream suites: unit-core 67/67, hw-matrix **657/657** (round-3 559 +
  98 new q4 checks), normal AND reversed-readdir order
  (`qa/logs/round4/matrix-*.log`); ASan+UBSan clean; daemon stub syntax
  clean; both cppcheck CI invocations clean; `_FORTIFY_SOURCE=3
  -Wformat-truncation=2` clean; `bash -n` clean.
- Independent acceptance (`acceptance/run.sh`): targeted matrix **106/106
  PASS** in release AND sanitize modes (was 86/106), generated seed-412118
  **10,000/10,000 PASS**, `acceptance/logs/{release,sanitize}.md`,
  `generated.csv`, `run.log` in `qa/logs/round4/`.
- Mutations: 5/5 KILLED, 0 survived, 0 not-run (`qa/logs/round4/mutations.log`).
- UI doubles: BLOCKED locally (missing glib runtime); CI weston ui-gtk4 covers
  the real widget path on the final commit.
- BLOCKED integration (unchanged, honestly reported): private-bus real-method
  dispatch with a broker listener (only anonymous socketpair peer calls;
  no host bus touched), real Polkit authorization, full GTK scheduling,
  physical hardware. CI builds the real libsystemd daemon and GTK/Adwaita and
  runs the weston integration on the final commit.

## Changed assertions (with rationale)
- I7: `external-limit` now outranks `applied` in the status worst-rank, so a
  mixed applied/external dual-zone status reports `external-limit` (the
  acceptance expectation); pure-applied statuses are unchanged.
- Acceptance harness only: `extract.py` symbol list + variadic reply mock
  (documented above); no behavioral assertion in the supplied suite was
  weakened or replaced.

## Explicitly unresolved / blocked
- Widget-double UI run blocked on this host (no glib); real-GTK path covered
  by CI weston. Private D-Bus broker and real Polkit integration remain
  BLOCKED (no host bus access by design). No physical hardware validation
  was performed or claimed.

## Final handoff

- Final pushed commit on `vibe/qa-fixes-fb162d`: `29ce7bd24c913876ef1d8934637adb4322f21383`
  (implementation `067061a28aeaedebfd1c0caee6370bb4b2819992` + `-Wshadow` fix).
- CI on the final commit: run **50680229488** — SUCCESS
  https://github.com/Tobleorene/powercap-monitor/actions/runs/50680229488
  (real libsystemd + GTK/Adwaita builds, weston headless UI with
  `G_DEBUG=fatal-criticals`, ASan/UBSan, Valgrind, both cppcheck
  invocations, clang-tidy, shellcheck, readelf X11 gate, desktop/appstream
  validation, dpkg + lintian, apt install/purge smoke).
- PR #2 stays a DRAFT: https://github.com/Tobleorene/powercap-monitor/pull/2
  No merge, tag or release. All prior commits and Round-4 baseline evidence
  preserved (`acceptance/logs/baseline/`, `qa/logs/`).
