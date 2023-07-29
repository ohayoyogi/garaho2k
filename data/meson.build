conf = configuration_data()
conf.set('bindir', bindir)
conf.set('libexecdir', libexecdir)
conf.set('pkgdatadir', pkgdatadir)
conf.set('version', meson.project_version())
conf.set('compositor', get_option('compositor'))

configure_file(
  input: 'bananui-session.in',
  output: 'bananui-session',
  install_dir: bindir,
  configuration: conf,
  install: true
)

wayland_session_file = 'bananui.desktop'

configure_file(
  input: join_paths('wayland-sessions', wayland_session_file + '.in'),
  output: wayland_session_file,
  configuration: conf,
  install: true,
  install_dir: waylandsessiondir
)
