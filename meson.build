project(
    'powercap-monitor',
    'c',
    version: '1.1.0',
    license: 'MIT',
    meson_version: '>=1.1.0',
    default_options: [
        'c_std=c11',
        'warning_level=3',
        'werror=true',
        'buildtype=release',
    ],
)

cc = meson.get_compiler('c')

if cc.get_define('_FORTIFY_SOURCE') == ''
    add_project_arguments('-D_FORTIFY_SOURCE=2', language: 'c')
endif

add_project_arguments(
    '-fstack-protector-strong',
    cc.get_supported_arguments(
        '-Wpedantic',
        '-Wshadow',
        '-Wconversion',
        '-Wformat=2',
        '-Wnull-dereference',
        '-Wdouble-promotion',
        '-Wcast-qual',
        '-Wstrict-prototypes',
        '-Wmissing-prototypes',
    ),
    language: 'c',
)

subdir('src/core')
subdir('src/daemon')
subdir('src/gui')
subdir('data')

if get_option('tests')
    subdir('tests')
endif
