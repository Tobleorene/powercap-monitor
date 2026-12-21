# Maintainer release checklist

The candidate `b2fa81686d189d8a8dab52bb27fac7e8f6c0525b` has passed the defined software/hardware gates subject to the documented limitations. PR #2 was draft at the last verified candidate check. Nothing is merged or published by this documentation package.

## Before merge

- [ ] Accept the session-based Polkit model explicitly, or require owner-UID authorization and close that narrower requirement with focused regression and live authorization tests.
- [ ] Review this documentation against the intended final revision; retain historical QA logs instead of rewriting history.
- [ ] Review diff: documentation only if no new code change was requested. Check internal links and ensure older README/architecture claims are superseded.
- [ ] Choose a release number; reconcile Meson version, Debian changelog and any versioned metadata/filenames together. Do not publish an altered binary under the original v1.1.2 identity.
- [ ] Run CI on the exact intended release head; confirm all mandatory jobs and artifact generation. If production changes, rerun affected regression and physical checks rather than assuming prior evidence transfers. Record the reviewed commit and relationship to merge/tag commit.
- [ ] Decide whether physically exercised rollback, longer loads or additional hardware are required by the intended release scope. If not run, retain those limitations explicitly.

## Release artifact checklist

- [ ] Build the package from the chosen immutable release source; verify architecture, dependencies, package contents, version and checksum. Keep the old release available for rollback.
- [ ] Smoke-test install/upgrade, service startup and diagnostics for the actual release artifact. Retest version/packaging changes as appropriate. No forced sysfs writes or disabled system safeguards.
- [ ] Publish only after maintainer approval: release notes, matching package and SHA256SUMS generated with asset basenames (not build-machine-relative paths).
- [ ] Attach or link sanitized validation summaries. Keep raw evidence private until reviewed for hostnames, usernames, paths, IDs and unrelated journal content.
- [ ] Ensure public compatibility and security wording matches the tested scope. Do not claim all supported hardware has been physically tested.

## Recommended development checks

```sh
meson setup build -Ddaemon=enabled -Dgui=enabled -Dtests=true
meson compile -C build
meson test -C build --print-errorlogs
make sanitize
make shellcheck
make check-x11
dpkg-buildpackage -us -uc -b
```

Use a fresh build directory or Meson reconfigure if one exists. Additional acceptance scripts in `acceptance/` and `independent/` operate on virtual fixtures and private test routing; review their prerequisites and run unprivileged in an isolated workspace. Historical harnesses are not substitutes for the current gates. Never run real-hardware tests on an unattended machine. The legacy `tools/powercap-live-test.sh` is source-only and must be reviewed against the selected commit before use; it was not used as the final physical gate.

## Documentation installation

Copy the bundle's README.md and ARCHITECTURE.md over the corresponding repository documents and add the `docs/` files, on the existing PR branch or a dedicated documentation branch according to maintainer preference. Inspect `git diff` and new files before committing. This bundle deliberately contains no production source, binary package, raw private logs or release metadata changes. Do not treat this checklist as authorization to merge, tag or publish.
