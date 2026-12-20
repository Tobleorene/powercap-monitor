# Test matrix • 1.1.2

Run bash qa/run_all_tests.sh as an ordinary user at the pinned repository root. The runner checks the 40 baseline blobs before using line-based extracts. For later revisions review the extract boundaries and refresh the manifest in a separate test branch. Exit 1 is expected on this revision. Evidence for every row below is the matching ID in logs/run.log and logs/{debug,release,sanitize}.md. Equality of the expected and actual tuples plus exit zero is the criterion. The target column inside the tuple is the raw core output variable, unused for daemon calls. rc is a success count for direct apply and a mocked response code or condition elsewhere. The writes field counts attempted pc_write_text calls, including failures. Final file values and targets are in µW. A FAIL can reflect a stricter QA requirement than an existing API contract.

Each test uses a fresh temporary directory. A means MSR, M MMIO, P separate package, R reversed names, N no names, U unknown short name, D duplicate long, K both locked, S short locked, X short missing, C capped pair, L low pair. Normal order long/short/peak starts at 100/115/150 W. R reverses this. R10 assigns peak by the fixture oracle, invisible to the app. apply arguments are watts, fault and iterations. Fault 0 is normal, 1 refuses writes, 2 removes written attributes, 3 substitutes 70 W. Energy inputs are previous/current/range in µJ, seconds and repetitions. GPU vendor numbers are hexadecimal. F10 and F14 use fixtures/stock. See tests/check.py for exact inputs and tests/probe.c for callback setup.

|ID|Category|Requirement|Expected|Actual|Status|Evidence|
|---|---|---|---|---|---|---|
|EX1|Core|Existing suite|All checks|67/67|PASS|run.log unit-core|
|EX2|Matrix|Existing suite|All checks|273/273|PASS|run.log hw-matrix|
|EX3|UI|Existing GTK suite|Real callbacks|GTK/Adwaita unavailable|BLOCKED|run.log dependency output|
|UI1–5|GUI|Lifetime, Stock, missing sensors, denial, version|See register|Source review only|BLOCKED|BUG_REPORT.md|
|BUS|Integration|Private bus, PolicyKit, disconnect, timeout, concurrency, shutdown|No late writes or leaks|No libsystemd development files|BLOCKED|run.log|
|PKG|Lifecycle|Build, upgrade, reinstall, remove, purge|Clean isolated VM|No disposable system image|BLOCKED|QA_REPORT.md|
|PERF|Resources|CPU, RSS, threads, FDs, fork tracing, latency, soak|Measured daemon and GUI|No full binaries|BLOCKED|QA_REPORT.md|
|HW|Physical|Thermals, watchdog, AC, suspend, PCI|Controlled observations|Manual only|NOT RUN|HARDWARE_VALIDATION_PLAN.md|
|SEQ|Continuity|Reset, range changes, source switches and ambiguous wraps|Invalidate uncertain samples|No live telemetry sequence|NOT RUN|BUG_REPORT.md|
|TS|Concurrency|TSan on GTK worker|No races|Single-thread harness only|SKIPPED|run.log|

## Independent release cases

|ID|Requirement and fixture|Probe input|Expected|Actual|Status|
|---|---|---|---|---|---|
|E01|Interval power in W, invalid = -1|energy 0 25000000 100000000 1 10000|25|25|PASS|
|E02|Interval power in W, invalid = -1|energy 10000000 22500000 100000000 0.5 1|25|25|PASS|
|E03|Interval power in W, invalid = -1|energy 100000000 100000000 100000000 1 1|0|0|PASS|
|E04|Interval power in W, invalid = -1|energy 0 1000000 100000000 2 1|0.5|0.5|PASS|
|E05|Interval power in W, invalid = -1|energy 99000000 1000000 100000000 1 1|2|2|PASS|
|E06|Interval power in W, invalid = -1|energy 1 2 3 0 1|-1|-1|PASS|
|E07|Interval power in W, invalid = -1|energy 1 2 3 -1 1|-1|-1|PASS|
|E08|Interval power in W, invalid = -1|energy 1 2 3 nan 1|-1|-1|PASS|
|E09|Interval power in W, invalid = -1|energy 1 2 3 inf 1|-1|0|FAIL|
|E10|Interval power in W, invalid = -1|energy 0 2000000 1000000 1 1|-1|2|FAIL|
|E11|Interval power in W, invalid = -1|energy 2000000 0 1000000 1 1|-1|-1|PASS|
|E12|Interval power in W, invalid = -1|energy 1 0 0 1 1|-1|-1|PASS|
|E13|Interval power in W, invalid = -1|energy 0 1 2 1e-06 1|1|1|PASS|
|E14|Interval power in W, invalid = -1|energy 0 1000000 2000000 10000 1|0.0001|0.0001|PASS|
|D01|Package count and unambiguous writable pair ()|scan|0 0|0 0|PASS|
|D02|Package count and unambiguous writable pair ['A']|scan|1 1|1 1|PASS|
|D03|Package count and unambiguous writable pair ['M']|scan|1 1|1 1|PASS|
|D04|Package count and unambiguous writable pair ['A', 'M']|scan|2 1|2 1|PASS|
|D05|Package count and unambiguous writable pair ['A', 'P']|scan|2 1|2 1|PASS|
|D06|Package count and unambiguous writable pair ['U']|scan|1 0|1 0|PASS|
|D07|Package count and unambiguous writable pair ['D']|scan|1 0|1 1|FAIL|
|D08|Package count and unambiguous writable pair ['N']|scan|1 0|1 1|FAIL|
|D09|Package count and unambiguous writable pair ['K']|scan|1 0|1 0|PASS|
|D10|Package count and unambiguous writable pair ['S']|scan|1 0|1 1|FAIL|
|D11|Package count and unambiguous writable pair ['X']|scan|1 0|1 1|FAIL|
|R01|Common verified limit, peak untouched ['A', 'M']|apply 25 0 1|rc 1, target 25000000, writes 4, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000,25000000,25000000,150000000|rc 1, target 25000000, writes 4, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000,25000000,25000000,150000000|PASS|
|R02|Common verified limit, peak untouched ['A', 'MK']|apply 25 0 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000,100000000,115000000,150000000|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000,100000000,115000000,150000000|FAIL|
|R03|Common verified limit, peak untouched ['K', 'M']|apply 25 0 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000,25000000,25000000,150000000|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000,25000000,25000000,150000000|FAIL|
|R04|Common verified limit, peak untouched ['S']|apply 25 0 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,115000000,150000000|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,115000000,150000000|PASS|
|R05|Common verified limit, peak untouched ['X']|apply 25 0 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,150000000|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,150000000|FAIL|
|R06|Common verified limit, peak untouched ['A']|apply 25 1 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|R07|Common verified limit, peak untouched ['A']|apply 25 2 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files -,-,150000000|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files -,-,150000000|PASS|
|R08|Common verified limit, peak untouched ['A']|apply 25 3 1|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 70000000,70000000,150000000|rc 0, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 70000000,70000000,150000000|PASS|
|R09|Common verified limit, peak untouched ['R']|apply 25 0 1|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 150000000,25000000,25000000|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 150000000,25000000,25000000|PASS|
|R10|Common verified limit, peak untouched ['RN']|apply 25 0 1|rc 0, target 25000000, writes 0, peak attempts 0, cache 0.000000, drift 0, files 150000000,115000000,100000000|rc 1, target 25000000, writes 2, peak attempts 1, cache 0.000000, drift 0, files 25000000,25000000,100000000|FAIL|
|R11|Common verified limit, peak untouched ['A', 'ML']|apply 65 0 1|rc 1, target 40000000, writes 4, peak attempts 0, cache 0.000000, drift 0, files 40000000,40000000,150000000,40000000,40000000,150000000|rc 1, target 65000000, writes 4, peak attempts 0, cache 0.000000, drift 0, files 65000000,65000000,150000000,40000000,40000000,150000000|FAIL|
|B01|Clamp positive, truncate sub-microW, reject invalid|apply 15 0 1|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|PASS|
|B02|Clamp positive, truncate sub-microW, reject invalid|apply 115 0 1|rc 1, target 115000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 115000000,115000000,150000000|rc 1, target 115000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 115000000,115000000,150000000|PASS|
|B03|Clamp positive, truncate sub-microW, reject invalid|apply 14.999999 0 1|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|PASS|
|B04|Clamp positive, truncate sub-microW, reject invalid|apply 115.000001 0 1|rc 1, target 115000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 115000000,115000000,150000000|rc 1, target 115000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 115000000,115000000,150000000|PASS|
|B05|Clamp positive, truncate sub-microW, reject invalid|apply 25.125 0 1|rc 1, target 25125000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25125000,25125000,150000000|rc 1, target 25125000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25125000,25125000,150000000|PASS|
|B06|Clamp positive, truncate sub-microW, reject invalid|apply 25.0000009 0 1|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000|rc 1, target 25000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000|PASS|
|B07|Clamp positive, truncate sub-microW, reject invalid|apply 0 0 1|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|FAIL|
|B08|Clamp positive, truncate sub-microW, reject invalid|apply -1 0 1|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|FAIL|
|B09|Clamp positive, truncate sub-microW, reject invalid|apply nan 0 1|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|FAIL|
|B10|Clamp positive, truncate sub-microW, reject invalid|apply inf 0 1|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|FAIL|
|B11|Clamp positive, truncate sub-microW, reject invalid|apply -inf 0 1|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|FAIL|
|B12|Clamp positive, truncate sub-microW, reject invalid|apply 1e300 0 1|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 15000000, writes 2, peak attempts 0, cache 0.000000, drift 0, files 15000000,15000000,150000000|FAIL|
|R12|1000 alternating writes per constraint|apply 25 0 1000|rc 1000, target 26000000, writes 4000, peak attempts 0, cache 0.000000, drift 0, files 26000000,26000000,150000000,26000000,26000000,150000000|rc 1000, target 25000000, writes 4000, peak attempts 0, cache 0.000000, drift 0, files 25000000,25000000,150000000,25000000,25000000,150000000|FAIL|
|F01|Parse None|load|0 0 0 0 0|0 0 0 0 0|PASS|
|F02|Parse ''|load|0 0 0 0 0|0 0 0 0 0|PASS|
|F03|Parse 'broken'|load|0 0 0 0 0|0 0 0 0 0|PASS|
|F04|Parse 'limit_uw=9x'|load|0 0 0 0 0|0 0 0 0 0|PASS|
|F05|Parse 'limit_uw=-1'|load|0 0 0 0 0|1 -1 0 0 0|FAIL|
|F06|Parse 'limit_uw=99999999999999999999999'|load|0 0 0 0 0|0 0 0 0 0|PASS|
|F07|Parse 'limit_uw=1\nlimit_uw=2'|load|0 0 0 0 0|1 2 0 0 0|FAIL|
|F08|Parse 'foo=4\nlimit_uw=25000000'|load|1 25000000 0 0 0|1 25000000 0 0 0|PASS|
|F09|1000 complete round trips|save|1000 25000000 150000000 100000000 115000000|1000 25000000 150000000 100000000 115000000|PASS|
|F10|Restart with saved originals|boot|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000 stock intact=True|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000 stock intact=True|PASS|
|F11|fsync ENOSPC preserves prior bytes|full|0 0 0 0 0 prior intact=True|0 0 0 0 0 prior intact=True|PASS|
|F12|Surface read-only persistence failure|allow|rc -1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000, saved False|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000, saved False|FAIL|
|F13|No implicit boot change without saved cap|boot|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000, saved False|rc 1, target 0, writes 2, peak attempts 0, cache 100.000000, drift 0, files 100000000,100000000,150000000, saved True|FAIL|
|W01|Drift then second tick and 15s rearm|watch|rc 1, target 0, writes 4, peak attempts 0, cache 25.000000, drift 1, files 25000000,25000000,150000000|rc 1, target 0, writes 4, peak attempts 0, cache 25.000000, drift 1, files 25000000,25000000,150000000|PASS|
|W02|Idle timer leaves hardware alone|idle|rc 1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc 1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|W03|Failed 65 W request must retain prior 25 W|retry|rc -1, target 0, writes 6, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|rc -1, target 0, writes 6, peak attempts 0, cache 65.000000, drift 0, files 65000000,65000000,150000000|FAIL|
|W04|Resume without active target|resume|rc 0, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000, saved False|rc 0, target 0, writes 2, peak attempts 0, cache 15.000000, drift 0, files 15000000,15000000,150000000, saved True|FAIL|
|A01|Authorization denial|deny|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A02|Authorized set|allow|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|PASS|
|G01|GPU count, substantiated state and W []|gpu|0 unknown -1|0 unknown -1|PASS|
|G02|GPU count, substantiated state and W [('8086', 'active')]|gpu|0 unknown -1|0 unknown -1|PASS|
|G03|GPU count, substantiated state and W [('10de', 'active')]|gpu|1 active 12.5|1 active 12.5|PASS|
|G04|GPU count, substantiated state and W [('1002', 'active')]|gpu|1 active 12.5|1 active 12.5|PASS|
|G05|GPU count, substantiated state and W [('10de', None)]|gpu|1 unknown -1|1 unknown -1|PASS|
|G06|GPU count, substantiated state and W [('10de', 'suspending')]|gpu|1 unknown -1|1 D3cold -1|FAIL|
|G07|GPU count, substantiated state and W [('10de', 'suspended')]|gpu|1 unknown -1|1 D3cold -1|FAIL|
|G08|GPU count, substantiated state and W [('8086', 'active'), ('10de', 'active')]|gpu|1 active 12.5|1 active 12.5|PASS|
|G09|GPU count, substantiated state and W [('1002', 'active'), ('10de', 'active')]|gpu|2 active 12.5|2 active 12.5|PASS|
|T01|1000 NVMe maximum polls in C|poll|1000 62|1000 62|PASS|
|T02|Missing sensor stays absent|poll|0 -1|0 -1|PASS|
|F14|Restart from capped pair with saved originals|boot|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000 stock intact=True|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000 stock intact=True|PASS|
|W05|Recover after zone disappears and returns|recover|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|PASS|
|A03|SetLimitWatts validation and non-root auth setup|method nan|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A04|SetLimitWatts validation and non-root auth setup|method inf|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A05|SetLimitWatts validation and non-root auth setup|method -inf|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A06|SetLimitWatts validation and non-root auth setup|method 0|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A07|SetLimitWatts validation and non-root auth setup|method -1|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A08|SetLimitWatts validation and non-root auth setup|method 1001|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A09|SetLimitWatts validation and non-root auth setup|method missing|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A10|SetLimitWatts validation and non-root auth setup|method offline|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000|PASS|
|A11|SetLimitWatts validation and non-root auth setup|method 25|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000|PASS|
|R13|Authorized partial dual apply must report failure|allow|rc -1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000,100000000,115000000,150000000|rc 1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000,100000000,115000000,150000000|FAIL|

## QA round 2 additions (branch vibe/qa-fixes-fb162d)

Round-2 harness re-run: `qa/logs/fixed2.md` — 82/91 PASS (residual 9 = intended
new semantics, see QA_ROUND2_FIX_NOTES.md). New upstream regression suite
`test_qa2_regressions` in tests/test_matrix.c (q2-preflight, q2-ambig,
q2-ceiling, q2-unknown, q2-common, q2-stock, q2 energy checks). Changed
expectations: brokenall bounds-unknown refusal (QA2-03), amd-telemetry
out-of-range energy samples (QA2-09), test_ui no-local-RAPL-power (QA2-07).
Local gates: qa/logs/round2-local.md (meson 67+373 OK, ASan+UBSan OK, strict
compile OK, daemon stub OK, fanalyzer/cppcheck OK). Real libsystemd/GTK/weston
builds and Valgrind/lintian run in PR CI only.

## QA round 3 additions (branch vibe/qa-fixes-fb162d)

Round-3 acceptance suite `test_qa3_regressions` in tests/test_matrix.c:
q3 ceiling fixtures (65/20, 20/65, 64.5/65, below-min, missing reading, two
clean zero-write ticks, persistent-lower vs raised drift), q3 fresh-status
fixtures (dual apply 2/2, partial, external, zones-gone unavailable with
stale-cache rejection, no-cap), q3 partial-write fixtures (/dev/full
write-after-preflight, /dev/null read-back, zone disappearance, single
backend + telemetry-only), q3 bounds provenance (firmware vs observed,
contradictory-min refusal), per-zone stock save/load/merge/restore and
persistence-failure restart, power-sample validity/reset. Changed
expectations with rationale in QA_ROUND3_FIX_NOTES.md (q2-ambig now refuses
ambiguous backends; locked apply reports applied=0; lower external limits are
not drift; AMD telemetry-only zone role). GUI consumes daemon status incl.
PowerValid via powercap_window_apply_status_variant (test_ui). Matrix suite:
559 checks, pass in normal AND reversed readdir order (qa/logs/round3/).
