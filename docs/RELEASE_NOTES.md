# Release notes — v1.2.0 (draft; publication pending maintainer approval)

Source candidate: `b2fa81686d189d8a8dab52bb27fac7e8f6c0525b` (validated production code) · PR [#2](https://github.com/Tobleorene/powercap-monitor/pull/2). The package identifies itself as `1.2.0` (Meson, Debian changelog, AppStream metainfo). The tag, GitHub release and SHA256SUMS asset are published only after explicit maintainer approval.

## Highlights since the original v1.1.2

- Safer constraint identification and dual-zone enforcement with explicit partial/degraded status and known-backend inventory.
- Protective lower-only automatic ceiling reapplication, fresh observations and committed/effective limit separation.
- Per-zone stock capture and restoration, offline snapshot retention, legacy migration and strict shared transactional state validation.
- Dedicated RestoreStock D-Bus operation with exact/clamped results and error reporting rather than an unconditional claim of restoration.
- Daemon-owned package power telemetry, source-aware energy sampling, invalid-value clearing and asynchronous GUI callback fixes.
- Expanded regression coverage for malformed persistence, missing inventory, recovery, callback ordering, authorization dispatch and energy counter behavior. Fixed a recovery test assertion defect without changing production code in the final commit.

## Validation

Independent regression passed on the production-identical predecessor (106 targeted in each release/sanitizer build, 10,000 generated cases, five mutants killed); final test-only patch passed supplemental tests and CI. Local maintainer build passed 67 core + 983 virtual hardware checks and GTK. The reference Intel i7-13620H laptop completed 13 scoped validation stages, including stress at 20/25/30 W, resume, reboot, exact stock restoration and denial of both write methods from a non-session user context. PL4 remained 150 W in sampled snapshots. See [validation](VALIDATION.md) for the evidence boundaries.

## Important changes for users

Automatic enforcement treats the requested limit as a ceiling, not an obligation to raise lower firmware settings. The effective limit may be lower. Stock restores recorded per-zone PL1/PL2 and removes the active cap on successful restore; it does not restore all CPU/profile settings. A missing backend may cause a degraded or refused operation rather than success. A corrupt state file is not applied automatically.

## Known limitations and security note

Current Polkit policy grants active local session contexts, not exclusively the session owner's UID. Off-session rejection was verified for both write methods. Maintainer acceptance or resolution of this trust model is pending. No claims of universal hardware compatibility, proven game performance, long-term thermal safety, physically exercised rollback or exhaustive security assurance. GPU/fan sensor availability varies. See [security model](SECURITY_MODEL.md).

## Upgrade

Back up matching state and keep the checksum-verified previous package. Install only the verified new package; package scripts can start the service and apply saved settings. Check physical values and live status before resuming heavy workloads. The published v1.1.2 release artifact is not the tested candidate; it contains older code.
