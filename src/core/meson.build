core_sources = files(
    'pc_util.c',
    'pc_discover.c',
    'pc_rapl.c',
    'pc_energy.c',
    'pc_state.c',
    'pc_diag.c',
)

core_lib = static_library(
    'powercap_core',
    core_sources,
    include_directories: include_directories('.'),
    pic: true,
)

core_dep = declare_dependency(
    link_with: core_lib,
    include_directories: include_directories('.'),
)
