gtk4_dep = dependency('gtk4', required: get_option('gui'), include_type: 'system')
libadwaita_dep = dependency('libadwaita-1', required: get_option('gui'), include_type: 'system')

if gtk4_dep.found() and libadwaita_dep.found()
    executable(
        'powercap-gui',
        files('main.c', 'window.c', 'telemetry.c', 'selftest.c'),
        dependencies: [core_dep, gtk4_dep, libadwaita_dep],
        c_args: ['-DPC_VERSION_STRING="@0@"'.format(meson.project_version())],
        install: true,
    )
else
    warning('gtk4/libadwaita not found: powercap-gui will not be built (set -Dgui=enabled on a GNOME distro with libgtk-4-dev libadwaita-1-dev)')
endif
