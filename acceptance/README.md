# Reproduce acceptance v4

Use a fresh ordinary-user checkout of Tobleorene/powercap-monitor at 412b118fd32eacaf0bb6c021c98bf0045cc50d6e. Copy this acceptance directory into the repository root. Preserve the archive since each run replaces local logs. Run both scripts separately even when the first returns 1.

```sh
bash acceptance/run.sh
bash acceptance/extra.sh
```

Both returned 1 on this revision due to failed invariants. The second reads the first release matrix. Build directories and test scenarios are temporary. The scripts use Bash, Python 3.9+, GCC with GNU ld wrapping, libsystemd.so.0 and libglib-2.0.so.0 on Linux x86-64. Runtime ABI declarations cover only the symbols exercised. No privileged execution. An attempted separate dbus-run-session failed to bind a listening socket. The successful tests use only an anonymous connected socketpair. No host bus is used.

extract.py selects functions by name and startup statements by semantic anchors. ui.py selects two window callback bodies and the telemetry struct. No source line slices or blob gates. An incompatible refactor should be reviewed before adjusting the extraction code. The fixture builder is in suite.py. All test processes use private fx/ and state/ directories. The write wrapper aborts on non-fixture paths. Source manifest entries document provenance only. Existing tests use their own temporary roots. logs/run.log records builds, command values, decoded properties, helper responses, exits and scenario results. The printed ok code is meaningful for set, restore, apply and auto. For status read the decoded fields. The applied and partial variables are raw core outputs only. D-Bus errors are represented by named mock responses.

Default package values in W are long 65, short 65, peak 150, long max 115, fallback minimum 15. Roles occupy slots 0, 1, 2. Fixtures use µW on disk. Missing or malformed values are marked ?. peakOK checks wrapper counts and remaining peak bytes. A target is live W. saved and last are µW. Fault syntax @type ordinal counts attempted writes from 1. Type 1 fails a write, 2 blocks subsequent readback, 3 substitutes 73 W, 4 removes the other zone, 5 fails PL1 reads during refresh and verification. Forced order 1 is MSR first, 2 MMIO first. K8 observes stderr as well as file values.

The generated CSV uses Python Random(412118). Each row resets the two values and scans before enforcement. Kinds 0–2 exercise valid random inputs, PL1 just below and PL2 at the upper tolerance boundary. Kind 3 scans 65 W then changes PL1 to 5–14 W and blocks its reads. Kind 4 scans valid PL2 then corrupts it. Invalid pairs require failure with zero writes. Valid pairs above ceiling plus 1 W are lowered independently. No lower input may increase. Counts describe a deliberately fault-heavy corpus, not field prevalence. The CSV lists original numeric PL2 for kind 4, with ? for its invalid state. Generated peak is the attempted write count.

mutations.py changes single expressions in temporary copies. Only a PASS becoming FAIL kills a mutant. The matrix is a frozen observation. Compare reruns to the files in logs/ rather than regenerating the historical report.
