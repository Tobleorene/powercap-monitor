test_core = executable(
    'test_core',
    'test_core.c',
    dependencies: core_dep,
)
test_matrix = executable(
    'test_matrix',
    'test_matrix.c',
    dependencies: core_dep,
)

test('unit-core', test_core)
test('hw-matrix', test_matrix)

if gtk4_dep.found() and libadwaita_dep.found()
    test_ui = executable(
        'test_ui',
        'test_ui.c',
        files('../src/gui/window.c', '../src/gui/telemetry.c'),
        include_directories: include_directories('../src/gui'),
        dependencies: [core_dep, gtk4_dep, libadwaita_dep],
    )
    test('ui-gtk4', test_ui, env: ['G_DEBUG=fatal-criticals'])
endif
