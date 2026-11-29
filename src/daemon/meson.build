libsystemd_dep = dependency('libsystemd', required: get_option('daemon'), include_type: 'system')

if libsystemd_dep.found()
    executable(
        'powercapd',
        'powercapd.c',
        dependencies: [core_dep, libsystemd_dep],
        install: true,
    )
else
    warning('libsystemd not found: powercapd will not be built (set -Ddaemon=enabled on a distro with libsystemd-dev)')
endif
