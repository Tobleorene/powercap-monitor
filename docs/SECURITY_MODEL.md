# Security and authorization

## Trust boundary

`powercapd` is a privileged system service, and the GUI is a normal user process. The daemon authorizes mutating D-Bus requests using the caller's system-bus identity and the installed Polkit authority. The two write actions are `io.github.powercap.daemon.set-limit` and `io.github.powercap.daemon.restore-stock`. Read status/bounds are available without write authorization.

The shipped defaults for both write actions are `allow_any=no`, `allow_inactive=no`, `allow_active=yes`. These are **session-based** defaults; they do not impose a caller UID = session owner UID rule or a GUI-only restriction. The executable-path annotation is not proof that only the GUI can call a method. Local administrative Polkit rules may affect outcomes. The code also has a root-only fallback when initiating the Polkit request fails; a normal negative authorization result is not converted into an allow. The authorization path uses the real D-Bus sender, not a caller-supplied UID.

The service config includes NoNewPrivileges, ProtectSystem=strict, ProtectHome, PrivateTmp, PrivateDevices, kernel protection directives, limited capabilities (CAP_DAC_OVERRIDE/CAP_FOWNER), MemoryDenyWriteExecute, namespace and syscall restrictions, and explicitly permitted paths. These are defense in depth, not proof of isolation or absence of vulnerabilities.

## Observed physical authorization behavior

On the reference machine, both active-user action queries succeeded. An administrator-created `sudo -u nobody` process remained inside the active user's cgroup: both action queries succeeded, and a real SetLimitWatts request changed 25 W to 20 W and persisted it. A `nobody` transient service outside the active session was denied by the installed Polkit authority and by both actual D-Bus mutating methods. Each denied D-Bus call returned `not authorized` with exit 1; before/after persistence SHA-256 and all ten sampled constraint values were identical. Final status was 25 W, 2/2 verified and enforcing.

This establishes the behavior of the current session policy on the tested machine. It does not establish an unprivileged escalation or an authorization bypass: creating the first differing-UID context used administrator sudo. Nor does it establish owner-only authorization. Active-context differing-UID RestoreStock was queried, not executed. Remote sessions, other local rules and every possible process context were not exhaustively tested. The snapshot comparison is not syscall-level proof that no transient writes occurred.

## Release policy decision (pending)

The maintainer must explicitly accept the existing session-based trust boundary for the intended deployment or require a narrowly scoped owner-UID policy change and corresponding tests. Do not describe the release as owner-only or universally hardened. Prefer trusted single-user desktop deployment until this decision is made. Never solve authorization errors by broadly granting write access to sysfs or disabling Polkit, firmware safeguards, Secure Boot or kernel lockdown.

Report suspected security issues privately to the maintainer if a private contact route is available. Include the tested commit, OS, context, actual/expected behavior and sanitized evidence; avoid exposing other users' data. No formal vulnerability disclosure contact or response SLA is established by this document.
