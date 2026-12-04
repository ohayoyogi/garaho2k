project('bananui-shell', 'c',
        version: '0.2.0',
        license: 'GPLv3+',
        meson_version: '>= 0.54.0',
        default_options: [
          'warning_level=2',
          'werror=true',
          'buildtype=debugoptimized',
          'c_std=gnu11',
        ])

c_arguments = [
  '-Wno-missing-field-initializers',
  '-Wno-sign-compare',
  '-Wno-unused-parameter',
  '-Wno-error=unused-variable',
  '-Wno-error=unused-function',
  '-DBSH_VERSION="' + meson.project_version() + '"',
]

add_project_arguments(c_arguments, language: 'c')

cc = meson.get_compiler('c')

bananui = dependency('bananui2')
anthy = dependency('anthy')
cairo = dependency('cairo')
gdk_pixbuf = dependency('gdk-pixbuf-2.0')
gio = dependency('gio-2.0')
gnome_desktop = dependency('gnome-desktop-3.0')
gobject = dependency('gobject-2.0')
libcallaudio = dependency('libcallaudio-0.1')
libfeedback = dependency('libfeedback-0.0')
pangocairo = dependency('pangocairo')
wl_client = dependency('wayland-client')
wl_protocols = dependency('wayland-protocols')
xkbcommon = dependency('xkbcommon')
libm = cc.find_library('m')
librt = cc.find_library('rt')

wl_scanner = find_program('wayland-scanner')
wl_protocol_dir = wl_protocols.get_variable(pkgconfig: 'pkgdatadir')

prefix = get_option('prefix')
bindir = join_paths(prefix, get_option('bindir'))
datadir = join_paths(prefix, get_option('datadir'))
libexecdir = join_paths(prefix, get_option('libexecdir'))
add_project_arguments('-DBSH_LIBEXECDIR="' + libexecdir + '"', language: 'c')
pkgdatadir = join_paths(datadir, 'bananui')
desktopdir = join_paths(datadir, 'applications')
waylandsessiondir = join_paths(datadir, 'wayland-sessions')
superdservicesdir = join_paths(datadir, 'superd/services')

gnome = import('gnome')

subdir('data')
subdir('protocols')
subdir('src')
subdir('themes')
subdir('tests')

subdir('tools')
