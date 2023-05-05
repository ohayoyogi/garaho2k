project('bananui-shell', 'c',
        version: '0.0.1',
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
]

add_project_arguments(c_arguments, language: 'c')

cc = meson.get_compiler('c')

bananui = dependency('bananui2')
cairo = dependency('cairo')
if get_option('systemd')
  libsystemd = dependency('libsystemd')
  add_project_arguments('-DSYSTEMD', language: 'c')
endif
gio = dependency('gio-2.0')
gnome_desktop = dependency('gnome-desktop-3.0')
gobject = dependency('gobject-2.0')
mm_glib = dependency('mm-glib')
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
if prefix.contains('.local')
  systemddir = join_paths(prefix, 'share/systemd')
else
  systemddir = join_paths(prefix, 'lib/systemd')
endif
systemduserdir = join_paths(systemddir, 'user')
libexecdir = join_paths(prefix, get_option('libexecdir'))
pkgdatadir = join_paths(datadir, 'bananui')
desktopdir = join_paths(datadir, 'applications')
gnomesessiondir = join_paths(datadir, 'gnome-session')
waylandsessiondir = join_paths(datadir, 'wayland-sessions')

gnome = import('gnome')

subdir('data')
subdir('protocols')
subdir('src')
subdir('themes')
