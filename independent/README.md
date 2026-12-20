# Reproduce the independent gate

Use a fresh disposable clone of https://github.com/Tobleorene/powercap-monitor at 80fa6c24f6bbded9caa3fcc9e14ae3fa8ed5e313. Extract this archive separately. Copy only independent/ and evidence/ from the archive into the clone. The clone supplies its own acceptance/ directory. Keep the archive separately since the scripts replace logs. Run as an ordinary user with no hardware mount or host bus. No host service installation is needed.

The tested environment used x86-64 Linux, GCC 14.2, Python 3.12, Bash, GNU ld, ASan/UBSan, GLib and libsystemd 257.13. The runner can use installed libsystemd development headers. This sandbox used the seven upstream v257 headers listed in evidence/headers.sha256 under deps/systemd/. To reproduce that exact setup, take those named files from https://github.com/systemd/systemd/tree/v257/src/systemd and check the hashes. No third-party headers or binaries are bundled.

