project('bananui-clock', 'c',
        version: '0.0.1',
        license: 'LGPLv3+',
        meson_version: '>= 0.48.0',
        default_options: [
          'warning_level=2',
          'werror=true',
          'buildtype=debugoptimized',
          'c_std=gnu11',
        ])

c_arguments = [
  '-Wno-unused-parameter',
  '-Wno-error=unused-variable',
  '-Wno-error=unused-function',
]

add_project_arguments(c_arguments, language: 'c')

cc = meson.get_compiler('c')

bananui = dependency('bananui2')
glib = dependency('glib-2.0')
libalarmwakeup = cc.find_library('alarmwakeup')
libnotify = dependency('libnotify')

prefix = get_option('prefix')
bindir = join_paths(prefix, get_option('bindir'))

install_data('de.abscue.obp.Bananui.Clock.desktop', install_dir: 'share/applications')

subdir('src')
subdir('themes')
