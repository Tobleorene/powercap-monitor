# PowerCap Monitor — FINAL QA round fix notes (F1 + F2)

- **PR:** [#2](https://github.com/Tobleorene/powercap-monitor/pull/2) — **remains DRAFT**; not merged, not tagged, nothing published.
- **Branch:** `vibe/qa-fixes-fb162d`
- **Baseline under test (NO-GO):** `80fa6c24f6bbded9caa3fcc9e14ae3fa8ed5e313` (CI run 50680640897 success)
- **Commits:** `1428f54` (verbatim reconstruction of the independent suite + baseline evidence + v257 headers) → `36795d7` (the F1/F2 fix + regression tests + evidence) → **`be56a8632e7bceffd4f46d17f1788ecbc7bbae9f` (HEAD: valgrind uninit-read fix in the new matrix test + this handoff note)**
- **Exact tested SHA (PR head):** `be56a8632e7bceffd4f46d17f1788ecbc7bbae9f` on `vibe/qa-fixes-fb162d`
- **Specs:** `FINAL_ACCEPTANCE_REPORT(1).md` (NO-GO: 12/19 persistence + 4/8 inventory failures), `POWER_CAP_FINAL_TWO_FIXES.md` (scoped fix spec), `FINAL_ACCEPTANCE_TEST_PACKAGE.md` (supplemental sources + baseline logs).

## F1 — strict, transactional persisted-state parsing (was 12/19 FAIL → now 19/19 PASS)

**Root cause (confirmed by local repro `qa/logs/final/repro-80fa6c2.log`, byte-consistent with `evidence/baseline-final/additional.log`):** the two loaders in `src/core/pc_state.c` skipped failed numeric conversions (`if (!pc_parse_i64) continue`), used substring suffix matching (`strstr(rest, ".pl1_uw")` also matched `.pl1_uw.extra`), detected duplicates by nonzero value (zero-first accepted), required neither a present target nor paired zone fields, and did not clear outputs on every failure path; the loaders could disagree (S12).

**Fix (code):** `src/core/pc_state.c` — both `pc_state_load()` and `pc_state_load_zones()` now parse through **one shared validator** `pc_state_parse()` into a `pc_state_record`, then commit only on complete success:

- exact key syntax; every line must be a well-formed `key=value` with non-empty key;
- recognized global keys (`limit_uw`, `orig_pl4_uw`, `orig_pl1_uw`, `orig_pl2_uw`): complete numeric conversion + range check `[0, PC_MAX_SANE_POWER_UW]`; malformed recognized fields are **rejected, never skipped**; duplicates rejected with **presence tracked separately from value** (zero-first dup S05 and malformed dup S06 rejected);
- `limit_uw` must be **present** (0 is a valid inactive cap; S15 missing target rejected; S14 `limit_uw=oops` rejected);
- legacy stock globals are optional (old files may lack them — missing stock is never invented) but strictly validated when present — this preserves the accepted legacy migration shape (`foo=4\nlimit_uw=25000000\norig_pl1_uw=100000000` still loads, existing test_matrix/qa F08 expectations unchanged); **documented unknown-field policy:** unknown *non-zone* keys are tolerated as well-formed lines for forward compatibility, but can never weaken validation of known fields;
- `zone.<id>.pl1_uw` / `zone.<id>.pl2_uw`: **exact** end-suffix match (`.pl1_uw.extra` S11 rejected), non-empty well-formed sysfs-basename id (no `/`, whitespace, control chars; S10 `zone..pl1_uw` rejected), in-range value, no duplicate `(id,field)`, max `PC_RAPL_MAX_ZONES` zones, and **both paired fields required per zone** (S08/S09 rejected);
- malformed line / empty file / >8 zones / file ≥ read buffer (truncation) all rejected;
- on **any** failure — including early I/O failure (absent/unreadable file) — **all supplied outputs are cleared** and `false` returned (load.c sentinel contract: `legacyCleared=1`, `cleared=1`).

`pc_state_load()` public contract preserved: `true` = valid record with **active** cap (`limit_uw>0`); valid-inactive returns `false` with outputs set; absent/invalid returns `false` with outputs cleared. `pc_state_load_zones()` returns `true` only for a complete valid record. `src/daemon/powercapd.c` `run_daemon` (boot slice) and `run_reapply` check the loader results (both share the validator, so they cannot disagree) — a present-but-corrupt file logs `state file present but corrupt; ignoring it (no limit activated)` / `--reapply: state file corrupt; refusing to apply`, performs **zero constraint writes and never rewrites the file** (verified: `state unchanged True` for all invalid cases in both boot probe and compiled unprivileged `--reapply`).

**Tests:** supplemental `independent/verify.py` S01–S19 → **19/19 PASS** (boot + CLI); additive matrix tests `test_qa_final_state_valid` / `test_qa_final_state_invalid` in `tests/test_matrix.c` (S01–S19 equivalents plus early-IO clearing, malformed line, empty file, 9-zone overflow, ≥8192-byte truncation). hw-matrix now **983 checks** (was 657).

## F2 — committed ceiling vs temporary effective ceiling (was 4/8 FAIL → now 8/8 PASS + 8/8 recovery)

**Root cause (confirmed by repro):** `reapply_limit()` (`src/daemon/powercapd.c`) saved the clamped **effective** `applied` (40 W) over the durable committed target (65 W) whenever a visible backend's temporary max dropped, and did not check `inventory_missing()`; standalone `--reapply` did not seed the known-required inventory at all, so it logged full enforcement on the visible MSR zone only.

**Fix (code):** `reapply_limit()` now

- persists the **committed** `ceiling_uw = current_limit_w*1e6` via `pc_state_save_zones` — never the temporary clamped `applied`; only an explicit user `SetLimitWatts` (which sets `current_limit_w`) may replace the durable target;
- keeps `last_applied_uw = applied` as the distinct **effective** observation;
- computes `inventory_missing()` and, when `n_missing>0 || partial || applied != ceiling_uw`, logs `enforced cap X W (effective) on available control zones [...]; DEGRADED/incomplete: N known required backend(s) unavailable...; committed target 65.0 W preserved` — **never** a full-enforcement claim; the normal complete path keeps the original `enforced cap ... (ceiling) on control zones` message;
- `run_reapply()` seeds `known_req` from the persisted per-zone stocks exactly like `run_daemon`, keeps its tested **zero-exit** convention, and the constrained CLI now exits 0 while logging DEGRADED.

No-raise invariant retained: when the original ceiling returns, lower current limits are preserved (never forced upward — asserted in `test_qa_final_ceiling`).

**Tests:** supplemental `independent/verify.py` INVENTORY matrix → **8/8 PASS** (saved stays `limit_uw=65000000` in all four constrained paths resume/tick/boot/CLI; status RequiredZones=2 Partial=1 Enforcing=0 unchanged/correct); additive `independent/recovery_check.py` (new, separate from verify.py — original assertions untouched) → **8/8 PASS**: after both backends and the 115 W bound return and restart, `limit_uw=65000000` and `RequestedWatts=65.00` in all four paths, plus constrained-CLI `DEGRADED` evidence. Additive `test_qa_final_ceiling` in test_matrix covers the core-level separation (applied 40 ≠ committed 65, durable reload 65, no-raise on recovery, PL4 untouched).

## Harness / evidence handling (documented, minimal)

- `independent/{run.sh,fixture.py,load.c,dispatch.c,verify.py,README.md}` reconstructed **byte-verbatim** from `FINAL_ACCEPTANCE_TEST_PACKAGE.md` (commit 1428f54); assertions unchanged. `acceptance/` harness (`extract.py`, `bridge.h`, `probe.c`, `suite.py`, `run.sh`, `extra.sh`, `mutations.py`, `ui.*`) is **byte-unchanged** since 80fa6c2 (verified `git diff 80fa6c2..HEAD` empty) — all extract.py anchors and mutation anchor strings preserved; `python3 acceptance/extract.py` succeeds on the new daemon.
- **One** added line in `independent/run.sh` wires the additive `recovery_check.py`; pristine archive runner preserved at `evidence/baseline-final/run.sh.orig`.
- Baseline failing evidence preserved verbatim at `evidence/baseline-final/{additional.log,ci.txt,comparison.txt,headers.sha256,snapshot.sha256}` (old 80fa6c2 manifest kept there); fresh passing run at `evidence/additional.log`; new-revision manifest `evidence/snapshot-final-36795d7.sha256` (same 34 paths; convention verified against `git show 80fa6c2:...` hashes).
- `deps/systemd/`: the 7 upstream systemd **v257** headers named in `evidence/headers.sha256`, fetched from `github.com/systemd/systemd@src/systemd` (ref v257) and verified `sha256sum -c evidence/headers.sha256` → **7/7 OK**, so `independent/run.sh` (-Ideps) is self-contained and reproducible.
- `qa/run_all_tests.sh` + `qa/logs/source-blobs.txt` are the **round-1 legacy** harness, already stale at 80fa6c2 (15 blob mismatches pre-existing); superseded by `acceptance/` + `independent/`; left untouched as historical evidence, NOT run (not CI-gated).

## Verification record (actual commands / exit codes; logs in `qa/logs/final/`)

| Gate | Command | Result |
|---|---|---|
| Repro on 80fa6c2 | `bash independent/run.sh` | exit 1 — 12/19 S + 4/8 inventory FAIL (matches archive), saved `qa/logs/final/repro-80fa6c2.log` |
| Supplemental suite (fixed) | `bash independent/run.sh` | **exit 0** — DB1–DB8 8/8, S01–S19 19/19, INVENTORY 8/8, recovery_check 8/8 (`fails 0`); log `evidence/additional.log`, `qa/logs/final/post-fix-run.log` |
| Original targeted suite | `bash acceptance/run.sh` | **exit 0** — 106/106 PASS in release **and** sanitize builds; 10,000/10,000 generated (seed 412118); 67 unit + 983 matrix checks in both; `qa/logs/final/acceptance-run.log` |
| Mutations + GLib doubles | `bash acceptance/extra.sh` | mutations **5/5 KILLED**; `ui.py` 7/7 exit 0; `ui.c` glib link **BLOCKED locally** (no `libglib-2.0.so.0`) — CI weston job covers; `qa/logs/final/acceptance-extra.log` |
| Meson | `meson setup/compile/test` | exit 0 (2/2 tests OK); GUI+daemon skipped locally (no gtk4/libsystemd pkg-config) — CI builds them; daemon compiled+linked locally against real `libsystemd.so.0` via `deps/` headers (0 new warnings vs 80fa6c2) |
| Strict core | `gcc -std=c11 -Wall -Wextra -Wpedantic -Werror -Wconversion -Wformat=2 -Wshadow -Wformat-truncation=2 -O2 -D_FORTIFY_SOURCE=3 -c src/core/*.c` | clean; `-fanalyzer` clean |
| Sanitizers | ASan+UBSan+float-cast-overflow builds of test_core/test_matrix | 67 + 983 PASS, no diagnostics |
| Readdir order | `LD_PRELOAD=/tmp/revdir.so` reversed-readdir shim on strict builds | 67 + 983 PASS |
| cppcheck | CI gate1 (`--enable=all ... src/core tests/test_core.c tests/test_matrix.c`) | only the known pre-existing local-only `staticFunction` artifact on `pc_rapl_refresh` (present identically on pristine 80fa6c2; CI green on it); no new findings. gate2 (daemon+gui) **exit 0** |
| shellcheck scope | CI gate covers `data/powercapd-resume debian/post* tools/powercap-live-test.sh` (unchanged); `bash -n independent/run.sh` OK (shellcheck binary absent locally) | — |

## BLOCKED / NOT RUN locally (honest list)

- Real GTK4/Libadwaita build + Weston headless run (`G_DEBUG=fatal-criticals`): no gtk4/libadwaita dev packages in sandbox → **CI-only** (see CI run below).
- `acceptance/ui.c` GLib-double binary link: no `libglib-2.0.so.0` locally → CI-only (python `ui.py` 7/7 ran locally).
- Valgrind: binary absent locally → CI-only (ASan/UBSan ran locally instead).
- Standard broker / installed PolicyKit authority: **NOT run** — no claim about installed policy or host credentials; the 8/8 dispatch tests use a private in-process router with a simulated authority and the *unchanged* production vtable.
- Physical hardware validation: separate maintainer gate; all tests used isolated virtual sysfs (`POWERCAP_SYSFS_ROOT`/`POWERCAP_STATE_DIR`) as an unprivileged user. No host bus, no real hardware, no host permission changes.

## CI result

- Run on `36795d7`: [50685612946](https://github.com/Tobleorene/powercap-monitor/actions/runs/50685612946) — **failure**, Valgrind gate caught one uninitialized read in the *new* test helper (missing NUL after manual buffer append in `test_qa_final_state_invalid`); fixed in `be56a86`. All other gates had passed up to that step.
- Run on HEAD `be56a86`: **[50685916490](https://github.com/Tobleorene/powercap-monitor/actions/runs/50685916490) — success.** Valgrind (leak-check=full, error-exitcode=1): `ERROR SUMMARY: 0 errors` on test_core (67 checks) and test_matrix (983 checks); meson unit+matrix Ok: 2 Fail: 0; ASan+UBSan Ok; cppcheck gates clean (CI cppcheck 2.13); shellcheck clean; headless Weston UI (`G_DEBUG=fatal-criticals`) `ui-test: OK`; readelf X11 gate, desktop-file-validate, appstreamcli, dpkg+lintian, apt smoke all green.
- PR #2 verified `OPEN`, `isDraft=true`, head `be56a863` on `vibe/qa-fixes-fb162d` after the push.

## Standing constraints honored

PR #2 kept as **draft**; no merge, no tag, no release, no publish; all prior commits and QA evidence preserved; tests unprivileged on virtual fixtures only; actual commands/exit codes/logs recorded above; blockers reported as blocked.

---

# Release preparation — v1.2.0 (PR #2 remains DRAFT; nothing merged/tagged/published)

- **Release-preparation commit:** `959b9537ec3d181f271e3e2d9c382f47f11c8a75` on `vibe/qa-fixes-fb162d` (docs + version metadata + CI evidence-retention steps only; validated production code remains `b2fa8168...`).
- **Changed files:** `README.md`, `ARCHITECTURE.md` (replaced by the supplied bundle), new `docs/{USER_GUIDE,SECURITY_MODEL,VALIDATION,RELEASE_NOTES,MAINTAINER,HARDWARE_VALIDATION}.md`, `meson.build` (1.2.0), `debian/changelog` (new 1.2.0 entry), `data/io.github.powercap.Monitor.metainfo.xml` (1.2.0 release entry), `.github/workflows/ci.yml` (evidence-only artifact steps; packaging gates unchanged), `qa/logs/final/SHA256SUMS-1.2.0.txt`.
- **Hardware validation summary:** `docs/HARDWARE_VALIDATION.md` — sanitized (maintainer username and boot IDs redacted; raw evidence archive `PowerCap_Final_Hardware_Evidence.tar.gz` SHA-256 `bc771746...a630` stays private). Cross-UID active-session authorization (sudo -u nobody inside the active user's cgroup was allowed; off-session transient service denied for both write methods) is documented in `docs/SECURITY_MODEL.md`. Polkit policy file **unchanged**.
- **Docs verification:** 18/18 relative markdown links resolve (0 broken); metainfo XML well-formed locally; CI `desktop-file-validate` + `appstreamcli validate` passed.
- **CI:** run [50761475801](https://github.com/Tobleorene/powercap-monitor/actions/runs/50761475801) on `959b9537` — **success** (all gates incl. Valgrind 0 errors, cppcheck ×2, Weston UI, lintian `--fail-on error`, apt install/purge smoke: `Setting up powercap-monitor (1.2.0)`, service active).
- **Package:** CI `dpkg-buildpackage` → source version 1.2.0 → `powercap-monitor_1.2.0_amd64.deb` (54,410 bytes), retained as draft-PR job artifact (14-day retention, not a published release asset). Verified locally with `dpkg-deb`: Package `powercap-monitor`, **Version 1.2.0**, Architecture amd64; contents include `/usr/bin/powercapd`, `/usr/bin/powercap-gui`, `powercapd.service`, resume hook, desktop/metainfo/icon, D-Bus conf, Polkit policy.
- **Artifact checksum (SHA256SUMS, asset basename):** `3b90f25d400a9de55fc098149eb144b157aa36ea8b6ced0f4ef6879f0d4d00a9  powercap-monitor_1.2.0_amd64.deb` — CI log line and local `sha256sum -c` of the downloaded artifact agree (see `qa/logs/final/SHA256SUMS-1.2.0.txt`).
- **Remaining limitations:** session-based (not owner-UID-only) Polkit policy needs explicit maintainer acceptance before stable publication; physical validation covers one Erazer Deputy P60i (i7-13620H) at 20–30 W only — no universal hardware compatibility claim; rollback was prepared, not physically exercised; no independent wattmeter; raw hardware logs not published; local .deb build BLOCKED in this sandbox (no debhelper/GTK headers) — package built and verified via CI artifact instead.
- **Verdict:** release-ready **candidate** v1.2.0 on PR #2 (draft). Publication (merge/tag/release asset) awaits explicit maintainer approval.
