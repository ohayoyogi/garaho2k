project('bananui-shell', 'c',
        version: '0.0.1',
        license: 'GPLv3+',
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
cairo = dependency('cairo')
libsystemd = dependency('libsystemd')
gio = dependency('gio-2.0')
gnome_desktop = dependency('gnome-desktop-3.0')
gobject = dependency('gobject-2.0')
wl_client = dependency('wayland-client')
wl_protocols = dependency('wayland-protocols')
xkbcommon = dependency('xkbcommon')
librt = cc.find_library('rt')

wl_scanner = find_program('wayland-scanner')
wl_protocol_dir = wl_protocols.get_pkgconfig_variable('pkgdatadir')

protocols = [
  ['foreign-toplevel-management',
    ['protocols/wlr-foreign-toplevel-management-unstable-v1.xml']],
  ['input-method', ['protocols/input-method-unstable-v2.xml']],
  ['layer-shell', ['protocols/wlr-layer-shell-unstable-v1.xml']],
  ['phosh-private', ['protocols/phosh-private.xml']],
  ['screencopy', ['protocols/wlr-screencopy-unstable-v1.xml']],
  ['text-input', [wl_protocol_dir,
    'unstable/text-input/text-input-unstable-v3.xml']],
  ['virtual-keyboard', ['protocols/virtual-keyboard-unstable-v1.xml']],
  ['xdg-shell', [wl_protocol_dir,
    'stable/xdg-shell/xdg-shell.xml']],
]
protocol_sources = []
foreach proto : protocols
  name = proto[0]
  path = join_paths(proto[1])
  protocol_sources += custom_target(
    '@0@ protocol client header'.format(name),
    input: path,
    output: '@0@-client-protocol.h'.format(name),
    command: [wl_scanner, 'client-header', '@INPUT@', '@OUTPUT@']
  )
  protocol_sources += custom_target(
    '@0@ protocol marshalling code'.format(name),
    input: path,
    output: '@0@-client-protocol.c'.format(name),
    command: [wl_scanner, 'private-code', '@INPUT@', '@OUTPUT@']
  )
endforeach

subdir('src')
subdir('themes')

install_data(
  'bananui.desktop',
  install_dir: 'share/wayland-sessions'
)
