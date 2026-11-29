install_data('io.github.powercap.Monitor.desktop', install_dir: get_option('datadir') / 'applications')
install_data('io.github.powercap.Monitor.metainfo.xml', install_dir: get_option('datadir') / 'metainfo')
install_data('io.github.powercap.Monitor.svg', install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps')
install_data('io.github.powercap.Daemon.conf', install_dir: get_option('datadir') / 'dbus-1/system.d')
install_data('io.github.powercap.Daemon.policy', install_dir: get_option('datadir') / 'polkit-1/actions')
install_data('powercapd-resume', install_dir: '/lib/systemd/system-sleep', install_mode: 'rwxr-xr-x')

systemd = dependency('systemd', required: false, include_type: 'system')
if systemd.found()
    unit_dir = systemd.get_variable(
        'systemdsystemunitdir',
        pkgconfig_define: ['prefix', get_option('prefix')],
        default_value: get_option('prefix') / 'lib/systemd/system',
    )
else
    unit_dir = get_option('prefix') / 'lib/systemd/system'
endif
install_data('powercapd.service', install_dir: unit_dir)
