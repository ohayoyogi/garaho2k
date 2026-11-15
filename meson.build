project('bananui-clock', 'c',
        version: '0.1.0',
        license: 'GPLv3+',
        meson_version: '>= 0.54.0',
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
glib = dependency('glib-2.0', version: '>= 2.66')
gio = dependency('gio-unix-2.0')
add_project_arguments('-D_FILE_OFFSET_BITS=64', '-D_TIME_BITS=64', language: 'c')

prefix = get_option('prefix')
bindir = join_paths(prefix, get_option('bindir'))

install_data('de.abscue.obp.Bananui.Clock.desktop', install_dir: 'share/applications')

subdir('src')
subdir('themes')
subdir('data')
subdir('tests')
