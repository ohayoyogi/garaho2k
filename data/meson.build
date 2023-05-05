gsd_required_components = [
  'org.gnome.SettingsDaemon.A11ySettings',
  'org.gnome.SettingsDaemon.Color',
  'org.gnome.SettingsDaemon.Datetime',
  'org.gnome.SettingsDaemon.Housekeeping',
  'org.gnome.SettingsDaemon.Keyboard',
  'org.gnome.SettingsDaemon.MediaKeys',
  'org.gnome.SettingsDaemon.Power',
  'org.gnome.SettingsDaemon.PrintNotifications',
  'org.gnome.SettingsDaemon.Rfkill',
  'org.gnome.SettingsDaemon.ScreensaverProxy',
  'org.gnome.SettingsDaemon.Sharing',
  'org.gnome.SettingsDaemon.Smartcard',
  'org.gnome.SettingsDaemon.Sound',
  'org.gnome.SettingsDaemon.UsbProtection',
  'org.gnome.SettingsDaemon.Wacom',
  # 'org.gnome.SettingsDaemon.Wwan',
  'org.gnome.SettingsDaemon.XSettings',
]

desktop_required_components = gsd_required_components + [
  'de.abscue.obp.Bananui.Shell',
]

conf = configuration_data()
conf.set('bindir', bindir)
conf.set('libexecdir', libexecdir)
conf.set('pkgdatadir', pkgdatadir)
conf.set('version', meson.project_version())
conf.set('compositor', get_option('compositor'))
conf.set('required_components', ';'.join(desktop_required_components) + ';')
if get_option('systemd')
  conf.set('dbus_session', '')
  conf.set('hidden_under_systemd', 'X-GNOME-HiddenUnderSystemd=true')
  conf.set('session_manager', '--systemd')
else
  conf.set('dbus_session', 'dbus-run-session ')
  conf.set('hidden_under_systemd', '')
  conf.set('session_manager', '--builtin')
endif

configure_file(
  input: 'bananui-session.in',
  output: 'bananui-session',
  install_dir: bindir,
  configuration: conf,
  install: true
)

desktop_file = 'de.abscue.obp.Bananui.Shell.desktop'

configure_file(
  input: desktop_file + '.in',
  output: desktop_file,
  configuration: conf,
  install: true,
  install_dir: desktopdir,
)

session_file = 'bananui.session'

configure_file(
  input: session_file + '.in',
  output: session_file,
  configuration: conf,
  install: true,
  install_dir: join_paths(gnomesessiondir, 'sessions'),
)

wayland_session_file = 'bananui.desktop'

configure_file(
  input: join_paths('wayland-sessions', wayland_session_file + '.in'),
  output: wayland_session_file,
  configuration: conf,
  install: true,
  install_dir: waylandsessiondir
)

subdir('systemd')
