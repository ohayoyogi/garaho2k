alarm_common = static_library('alarm-common', 'alarm.c', dependencies: [glib, gio])
executable('bananui-clock', 'main.c', link_with: alarm_common,
  dependencies: [bananui, glib, gio], install: true, install_dir: bindir)
alarm_daemon = executable('bananui-alarmd', 'alarmd.c', link_with: alarm_common,
  dependencies: [glib, gio],
  c_args: ['-DCLOCK_PROGRAM="' + bindir / 'bananui-clock' + '"',
           '-DALARM_TONE="' + get_option('prefix') / get_option('datadir') / 'bananui/alarm.wav' + '"'],
  install: true, install_dir: bindir)
