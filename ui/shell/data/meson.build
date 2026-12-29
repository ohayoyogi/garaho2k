conf = configuration_data()
install_data('home.ini', install_dir: join_paths(get_option('sysconfdir'), 'bananui'))
install_data('labwc/rc.xml', install_dir: join_paths(pkgdatadir, 'labwc'))
install_data('labwc/start.sh', 'labwc/run.sh', install_dir: join_paths(pkgdatadir, 'labwc'), install_mode: 'rwxr-xr-x')
install_data('bananui-screen-record', install_dir: libexecdir, install_mode: 'rwxr-xr-x')
conf.set('bindir', bindir)
conf.set('libexecdir', libexecdir)
conf.set('pkgdatadir', pkgdatadir)
conf.set('version', meson.project_version())
conf.set('compositor', get_option('compositor'))
if get_option('superd')
  conf.set('session', join_paths(libexecdir, 'bananui-superd-session'))

  configure_file(
    input: 'bananui-shell.service.in',
    output: 'bananui-shell.service',
    install_dir: superdservicesdir,
    configuration: conf,
    install: true
  )

  configure_file(
    input: 'bananui-superd-session.in',
    output: 'bananui-superd-session',
    install_dir: libexecdir,
    configuration: conf,
    install: true
  )
else
  conf.set('session', join_paths(libexecdir, 'bananui-shell'))
endif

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

install_subdir('cellular-icons', install_dir: get_option('cellular_icon_dir'), strip_directory: true)
