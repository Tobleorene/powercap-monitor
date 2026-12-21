# Raw local gate log — QA round 2 (Sun, 20 Dec 2026 07:45:39 +0000)

## meson test (release build)

Ok:                2   
Fail:              0   

Full log written to /workspace/powercap-monitor/build/meson-logs/testlog.txt

## meson test (ASan+UBSan)

Ok:                2   
Fail:              0   

Full log written to /workspace/powercap-monitor/build-asan/meson-logs/testlog.txt

## QA probe harness re-run (fixed2)
|R13|Authorized partial dual apply must report failure|allow|rc -1, target 0, writes 2, peak attempts 0, cache 25.000000, drift 0, files 25000000,25000000,150000000,100000000,115000000,150000000|rc -1, target 0, writes 0, peak attempts 0, cache 0.000000, drift 0, files 100000000,115000000,150000000,100000000,115000000,150000000|FAIL|
9

## strict compile rc
OK src/core/pc_diag.c
OK src/core/pc_discover.c
OK src/core/pc_energy.c
OK src/core/pc_rapl.c
OK src/core/pc_state.c
OK src/core/pc_util.c
OK tests/test_core.c
OK tests/test_matrix.c

## daemon stub syntax check
daemon stub OK
