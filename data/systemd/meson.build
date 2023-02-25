# Based on data/systemd/meson.build from phosh

if get_option('systemd')

gsd_wants = ''
foreach component : gsd_required_components
  gsd_wants += 'Wants=' + component + '.target\n'
endforeach

session_dropins = [
  'gnome-session@bananui.target.d',
]

sessionconf = configuration_data()
sessionconf.set('gsd_wants', gsd_wants)

foreach session_dropin : session_dropins
  configure_file(
    input: 'bananui.session.conf.in',
    output: 'session.conf',
    install_dir: join_paths(systemduserdir, session_dropin),
    configuration: sessionconf,
    install: true
  )
endforeach

serviceconf = configuration_data()
serviceconf.set('libexecdir', libexecdir)
configure_file(
  input: 'de.abscue.obp.Bananui.Shell.service.in',
  output: 'de.abscue.obp.Bananui.Shell.service',
  install_dir: systemduserdir,
  configuration: serviceconf,
  install: true
)

install_data('de.abscue.obp.Bananui.Shell.target', install_dir: systemduserdir)

endif
