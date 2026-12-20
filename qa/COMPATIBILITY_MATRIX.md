# Compatibility by capability

No configuration was verified on physical hardware. Virtual verification only covers the behavior in the last column.

|Configuration|Evidence class|Boundary|
|---|---|---|
|Intel MSR or MMIO only|VERIFIED USING VIRTUAL FIXTURES|D02–03 discovery, single-zone writes in MSR tests|
|Dual Intel|VERIFIED USING VIRTUAL FIXTURES|R01 nominal, R02–03 and R11 inconsistent, unavailable for release|
|Locked or incomplete|VERIFIED USING VIRTUAL FIXTURES|D09–11 and R05, degraded detection unsafe|
|Multiple packages|VERIFIED USING VIRTUAL FIXTURES|D05 discovery only, no per-package guarantee|
|No RAPL|UNSUPPORTED|D01 no cap, other sensors independent|
|AMD telemetry through intel-rapl style tree|VERIFIED USING VIRTUAL FIXTURES|Existing matrix test_amd_telemetry, no AMD control guarantee|
|Intel integrated GPU|UNSUPPORTED|G02 excluded by vendor filter|
|NVIDIA, AMD, hybrid and multiple discrete GPUs|VERIFIED USING VIRTUAL FIXTURES|G03–09 enumeration, first device only for GUI. Actual wake behavior UNKNOWN|
|GNOME Wayland, other desktops, kernel versions, systemd sandbox|UNKNOWN|No live sessions or kernel matrix|
|Non-Linux|UNSUPPORTED|No Windows backend|

Pure interval math and bounds policy can be isolated as portable C. POSIX file I/O, Linux sysfs discovery and permissions need a backend. Service management, authorization, sd-event and D-Bus require an alternative service boundary on Windows. GTK and GTask may be reusable with a different transport and packaging. Physical counter semantics and supported controls require new validation.
